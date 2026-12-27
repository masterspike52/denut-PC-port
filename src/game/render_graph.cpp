#include "game/render_graph.h"

#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>

#include "core/caff.h"
#include "core/io/io_file.h"
#include "core/math.h"
#include "game/anim_player.h"
#include "game/asset_handlers.h"
#include "game/model_instance.h"
#include "libraries/d3d.h"
#include "render/renderer.h"

namespace
{
template <typename T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

// What a resolver reads its value from; only the fields known.
struct RenderStateContext
{
    uint8_t unk00[0x60];
    uint32_t isAlphaTested; // 0x60, alpha test on
    uint8_t unk64[0x134];
    uint32_t cullSetting; // 0x198, the cull setting: 100 or 101, else none
};

constexpr uint8_t kOpBindProperty = 32;
constexpr uint8_t kOpEnd = 29;
constexpr uint32_t kCullCw = 2;  // D3DCULL_CW on the Xbox
constexpr uint32_t kCullCcw = 6; // D3DCULL_CCW

// 0x82BC6AF8, shared by every getter of a word at 0x60.
uint32_t Get32_60(const RenderStateContext* context)
{
    return context->isAlphaTested;
}

// 0x82B49400, shared by every getter of a word at 0x198.
uint32_t Get32_198(const RenderStateContext* context)
{
    return context->cullSetting;
}

// 0x824E3AD0, the resolver SHADERCONSTANT_OFFSET gets.
void DoNothing(void*, uint8_t*, uint32_t)
{
}

// 0x82223F98, shared by every copy of a word.
void Ptr_Copy(const uint32_t* from, uint32_t* to)
{
    *to = *from;
}

const RenderStateResolver kResolvers[] = {DoNothing, RenderGraph_ResolveCullMode, RenderGraph_ResolveAlphaTestEnable};

uint32_t ResolverToken(RenderStateResolver resolver)
{
    for (uint32_t i = 0; i < std::size(kResolvers); ++i)
    {
        if (kResolvers[i] == resolver)
            return i + 1;
    }
    return 0;
}

// The name a kind looks up; 0 for a kind other than 0 or 1.
uint32_t PropertyName(const RenderGraphProperty* property, int32_t kind)
{
    if (kind == 0)
        return property->alternateName;
    if (kind == 1)
        return property->name;
    return 0;
}
} // namespace

RenderStateHook g_opTokenHook = nullptr;    // 0x82DC63CC
RenderStateHook g_stateTokenHook = nullptr; // 0x82DC63D0
RenderStateHook g_opDataHook = nullptr;     // 0x82DC63D4
RenderStateHook g_stateDataHook = nullptr;  // 0x82DC63D8

RenderStateResolver RenderStateResolver_FromToken(uint32_t token)
{
    return token && token <= std::size(kResolvers) ? kResolvers[token - 1] : nullptr;
}

// 0x82BC32D0. Sets up the shaders and declarations, then the vertex and index buffer headers.
void RenderResources_Init(RenderResources* resources)
{
    RenderResources_CreateShaders(resources);
    const auto* vertexBuffers = CaffAt<const RenderResourcesVertexBuffer>(resources->vertexBuffers);
    for (int32_t i = 0; i < resources->vertexBufferCount; ++i)
    {
        const RenderResourcesVertexBuffer& buffer = vertexBuffers[i];
        auto* const header = CaffAt<D3DVertexBuffer>(*CaffAt<const uint32_t>(buffer.bufferSlot));
        Common_util_827E2BD8(buffer.length, 0, 0, buffer.baseOffset, header);
        render::PrepareBuffer(*header);
    }
    const auto* indexBuffers = CaffAt<const RenderResourcesIndexBuffer>(resources->indexBuffers);
    for (int32_t i = 0; i < resources->indexBufferCount; ++i)
    {
        const RenderResourcesIndexBuffer& buffer = indexBuffers[i];
        auto* const header = CaffAt<D3DIndexBuffer>(buffer.buffer);
        Common_util_827E2C70(buffer.length, 0, buffer.format, 0, buffer.baseOffset, header);
        render::PrepareBuffer(*header);
    }
}

// 0x82BC6740. Pixel shaders first, then the vertex declarations, then the vertex shaders.
void RenderResources_CreateShaders(RenderResources* resources)
{
    const auto* pixelSlots = CaffAt<const uint32_t>(resources->pixelShaderSlots);
    const auto* pixelCode = CaffAt<const uint32_t>(resources->pixelShaderCode);
    for (int32_t i = 0; i < resources->pixelShaderCount; ++i)
        D3DPixelShader_Init(CaffAt<void>(*CaffAt<const uint32_t>(pixelSlots[i])), CaffAt<const void>(pixelCode[i]));
    const auto* declarationSlots = CaffAt<const uint32_t>(resources->declarationSlots);
    const auto* elements = CaffAt<const uint32_t>(resources->declarationElements);
    for (int32_t i = 0; i < resources->declarationCount; ++i)
    {
        void* const declaration = D3DDevice_CreateVertexDeclaration(CaffAt<const void>(elements[i]));
        *CaffAt<uint32_t>(declarationSlots[i]) = Caff_Address(declaration);
    }
    const auto* vertexSlots = CaffAt<const uint32_t>(resources->vertexShaderSlots);
    const auto* vertexCode = CaffAt<const uint32_t>(resources->vertexShaderCode);
    for (int32_t i = 0; i < resources->vertexShaderCount; ++i)
        D3DVertexShader_Init(CaffAt<void>(*CaffAt<const uint32_t>(vertexSlots[i])), CaffAt<const void>(vertexCode[i]));
}

// 0x82BC68F8. Binds each property op, then gives each unresolved state a resolver: the hooks', the lookup's, or
// the alpha test one by name.
void RenderStateProgram_Resolve(RenderStateProgram* program, RenderStateResolverLookup lookup)
{
    const auto* properties = CaffAt<const RenderGraphProperties>(program->properties);
    for (auto* op = CaffAt<RenderStateOp>(program->ops); op->opcode != kOpEnd;
         op = reinterpret_cast<RenderStateOp*>(reinterpret_cast<uint8_t*>(op) + op->size))
    {
        if (op->opcode != kOpBindProperty)
            continue;
        const uint32_t index = op->token;
        if (index >= AnimPlayer_util_82A038C8(properties))
            continue;
        const RenderGraphProperty* property;
        AnimPlayer_util_822702F8(properties, static_cast<int32_t>(index), &property);
        uint32_t name;
        Ptr_Copy(&property->name, &name);
        uint32_t token = 0;
        uint32_t data = 0;
        if (g_opTokenHook)
            g_opTokenHook(CaffAt<const char>(name), &token);
        else if (g_opDataHook)
            g_opDataHook(CaffAt<const char>(name), &data);
        op->token = token;
        op->resolverData = data;
    }

    auto* state = CaffAt<RenderStateEntry>(program->entries);
    for (uint32_t i = 0; i < program->entryCount; ++i, ++state)
    {
        if (state->token)
            continue;
        const char* const name = CaffAt<const char>(state->name);
        uint32_t token = 0;
        uint32_t data = 0;
        if (g_stateTokenHook)
            g_stateTokenHook(name, &token);
        else if (g_stateDataHook)
            g_stateDataHook(name, &data);
        if (!token && !data)
        {
            RenderStateResolver resolver = nullptr;
            if (lookup)
                lookup(name, &resolver);
            if (!resolver && !std::strcmp(name, "D3DRS_ALPHATESTENABLE"))
                resolver = RenderGraph_ResolveAlphaTestEnable;
            token = ResolverToken(resolver);
        }
        state->token = token;
        state->resolverData = data;
    }
}

// 0x82BC4670
void RenderStateProgram_Resolve_RenderGraph_DefaultResolver(RenderStateProgram* program)
{
    RenderStateProgram_Resolve(program, RenderGraph_DefaultResolver);
}

// 0x82BC45E0. The resolver for a state's name, or null.
void RenderGraph_DefaultResolver(const char* name, RenderStateResolver* out)
{
    if (!std::strcmp(name, "SHADERCONSTANT_OFFSET"))
        *out = DoNothing;
    else if (!std::strcmp(name, "D3DRS_CULLMODE"))
        *out = RenderGraph_ResolveCullMode;
    else
        *out = std::strcmp(name, "D3DRS_ALPHATESTENABLE") ? nullptr : RenderGraph_ResolveAlphaTestEnable;
}

// 0x82BC4580. Setting 100 culls clockwise faces, 101 counter-clockwise ones, anything else none.
void RenderGraph_ResolveCullMode(void* context, uint8_t* base, uint32_t offset)
{
    const uint32_t setting = Get32_198(static_cast<const RenderStateContext*>(context));
    uint32_t cull = 0;
    if (setting == 100)
        cull = kCullCw;
    else if (setting == 101)
        cull = kCullCcw;
    std::memcpy(base + offset, &cull, sizeof(cull));
}

// 0x82BC6868
void RenderGraph_ResolveAlphaTestEnable(void* context, uint8_t* base, uint32_t offset)
{
    const uint32_t enable = Get32_60(static_cast<const RenderStateContext*>(context));
    std::memcpy(base + offset, &enable, sizeof(enable));
}

// 0x82A038C8
uint32_t AnimPlayer_util_82A038C8(const RenderGraphProperties* properties)
{
    return properties ? static_cast<uint32_t>(properties->propertyCount) : 0;
}

// 0x822702F8. The index-th property, or null and false when it's out of range.
bool AnimPlayer_util_822702F8(const RenderGraphProperties* properties, int32_t index, const RenderGraphProperty** out)
{
    if (properties && out && index >= 0 && static_cast<uint32_t>(index) < static_cast<uint32_t>(properties->propertyCount))
    {
        *out = CaffAt<const RenderGraphProperty>(properties->properties) + index;
        return true;
    }
    // The Xbox stores through out even when it's null.
    if (out)
        *out = nullptr;
    return false;
}

// 0x82BC3388. Builds the graph's resources and resolves its state programs; 1 when the graph's version
// isn't "26.09.07.0039".
int32_t RenderGraph_Init(void*, const ModelAsset_10_54* graph)
{
    if (std::strncmp(graph->version, "26.09.07.0039", 14))
        return 1;
    RenderResources_Init(CaffAt<RenderResources>(graph->resources));
    if (graph->statePrograms)
        RenderStateProgram_Resolve_RenderGraph_DefaultResolver(CaffAt<RenderStateProgram>(graph->statePrograms));
    return 0;
}

// 0x82BC3428. Finds the index-th kind 1 property with the name; false without properties or a negative index.
bool RenderGraph_FindProperty(const ModelAsset_10_54* graph, const char* name, int32_t index,
                              const RenderGraphProperty** out)
{
    if (!graph || !graph->properties || index < 0 || !out)
        return false;
    return RenderGraphProperties_Find_thunk(CaffAt<const RenderGraphProperties>(graph->properties), name, index, out);
}

// 0x82A038A0. Orders index entries by hash, then by their second word.
int RenderGraphProperties_CompareEntries(const void* a, const void* b)
{
    const auto* left = static_cast<const RenderGraphPropertyIndex*>(a);
    const auto* right = static_cast<const RenderGraphPropertyIndex*>(b);
    const int32_t difference = static_cast<int32_t>(left->nameHash - right->nameHash);
    if (difference)
        return difference;
    return static_cast<int32_t>(left->duplicateIndex - right->duplicateIndex);
}

// 0x82A03920. Walks every property for the index-th one whose name compares equal.
bool RenderGraphProperties_FindNth(const RenderGraphProperties* properties, const char* name, int32_t index,
                                   int32_t kind, const RenderGraphProperty** out, RenderGraphNameCompare compare)
{
    *out = nullptr;
    if (!properties || !name || !compare)
        return false;
    const auto* property = CaffAt<const RenderGraphProperty>(properties->properties);
    const RenderGraphProperty* const end = property + properties->propertyCount;
    int32_t found = 0;
    for (; property < end; ++property)
    {
        const uint32_t nameAddress = PropertyName(property, kind);
        if (!nameAddress || compare(CaffAt<const char>(nameAddress), name))
            continue;
        if (found == index)
        {
            *out = property;
            return true;
        }
        ++found;
    }
    return false;
}

// 0x82A039F8. Looks the name's hash up in the kind's index when it has one; kinds other than 0 and 1 find nothing.
bool RenderGraphProperties_Find(const RenderGraphProperties* properties, const char* name, int32_t index,
                                int32_t kind, const RenderGraphProperty** out)
{
    // The Xbox clears *out here even when out is null.
    if (!properties || !name || !out)
    {
        if (out)
            *out = nullptr;
        return false;
    }
    uint32_t indexAddress;
    if (kind == 0)
        indexAddress = properties->alternateNameIndex;
    else if (kind == 1)
        indexAddress = properties->nameIndex;
    else
        return false;
    if (!indexAddress)
        return RenderGraphProperties_FindNth(properties, name, index, kind, out, std::strcmp);

    const RenderGraphPropertyIndex key = {AsyncIo_HashFileName(name), 0, 0};
    const auto* entries = CaffAt<const RenderGraphPropertyIndex>(indexAddress);
    const RenderGraphPropertyIndex* const end = entries + properties->propertyCount;
    const auto* entry = static_cast<const RenderGraphPropertyIndex*>(
        std::bsearch(&key, entries, properties->propertyCount, sizeof(RenderGraphPropertyIndex),
                     RenderGraphProperties_CompareEntries));
    int32_t found = 0;
    for (; entry && entry < end && entry->nameHash == key.nameHash; ++entry)
    {
        const auto* property = CaffAt<const RenderGraphProperty>(entry->property);
        if (std::strcmp(CaffAt<const char>(PropertyName(property, kind)), name))
            continue;
        if (found == index)
        {
            *out = property;
            return true;
        }
        ++found;
    }
    *out = nullptr;
    return false;
}

// 0x82A03B50
bool RenderGraphProperties_Find_thunk(const RenderGraphProperties* properties, const char* name, int32_t index,
                                      const RenderGraphProperty** out)
{
    return RenderGraphProperties_Find(properties, name, index, 1, out);
}

// 0x82A03910. The property's value word.
void AnimPlayer_util_82A03910(const RenderGraphProperty* property, uint32_t* out)
{
    *out = property->propertyValue;
}

// 0x82270340
void ModelRenderGraph_util(const RenderGraphProperty* property, uint32_t* out)
{
    if (property && out)
        AnimPlayer_util_82A03910(property, out);
}

// 0x82BC33F8
bool UsesStr_PART_s_helper_82BC33F8(const ModelAsset_10_54* graph, int32_t index, const RenderGraphProperty** out)
{
    if (!graph || !graph->properties || index < 0 || !out)
        return false;
    return AnimPlayer_util_822702F8(CaffAt<const RenderGraphProperties>(graph->properties), index, out);
}

// 0x82BC3458
void Ptr_Copy_wrapper(const RenderGraphProperty* property, uint32_t* out)
{
    if (property && out)
        Ptr_Copy(&property->name, out);
}

// 0x82BC3660
void World_util_82BC3660(const ModelAsset_10_54* graph, const RenderGraphObjects** out)
{
    *out = CaffAt<const RenderGraphObjects>(graph->objects);
}

// 0x82BC3B60
void World_util_helper_82BC3B60(const RenderGraphObjects* objects, uint32_t index, const RenderGraphObject** out)
{
    *out = CaffAt<const RenderGraphObject>(objects->objects) + index;
}

// 0x82BC3B78
void UsesStr_PART_s_helper_82BC3B78(const RenderGraphObjects* objects, const char* name, uint32_t* index)
{
    const auto* const list = CaffAt<const RenderGraphObject>(objects->objects);
    for (uint32_t i = 0; i < objects->objectCount; ++i)
    {
        if (std::strcmp(CaffAt<const char>(list[i].name), name) == 0)
        {
            *index = i;
            return;
        }
    }
    *index = 0xFFFFFFFF;
}

// 0x82A038E0
int32_t UsesStr_NOZZLE_helper_82A038E0(const RenderGraphProperties* properties, const RenderGraphProperty* property)
{
    if (!properties || !property)
        return -1;
    const auto index =
        static_cast<int32_t>(property - CaffAt<const RenderGraphProperty>(properties->properties));
    return index < 0 ? -1 : index;
}

// 0x82BC4490
void UsesStr_NOZZLE_helper(const ModelAsset_10_54* graph, const RenderGraphProperty* property, int32_t* index)
{
    if (graph && graph->animProperties && property && index)
        *index = UsesStr_NOZZLE_helper_82A038E0(CaffAt<const RenderGraphProperties>(graph->animProperties), property);
}

// 0x82BC44E8
bool RenderGraphProperties_Find_thunk_wrapper(const ModelAsset_10_54* graph, const char* name, int32_t index,
                                              const RenderGraphProperty** out)
{
    if (!graph || !graph->animProperties || index < 0 || !out)
        return false;
    return RenderGraphProperties_Find_thunk(CaffAt<const RenderGraphProperties>(graph->animProperties), name, index, out);
}

namespace
{
constexpr uint32_t AlignUp(uint32_t value, uint32_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

constexpr uint8_t kOpPairTextures = 67;
constexpr uint32_t kOctreeLeaf = 0x40000000;
constexpr uint32_t kOctreeOffset = 0x3FFFFFFF;
// The port's effects header, sized so the emitters after it stay aligned.
constexpr uint32_t kEffectsHeaderSize =
    AlignUp(static_cast<uint32_t>(sizeof(RenderGraphEffects)), static_cast<uint32_t>(alignof(RenderGraphEmitter)));

// A graph's hierarchy starts with this; kind 0 is a RenderGraphHierarchyRoot, kind 1 a lone RenderGraphHierarchyNode.
struct RenderGraphHierarchy
{
    uint8_t unk00[0xB];
    char version[0x11];    // 0x0B, the version
    uint32_t kind;         // 0x1C, the kind
    uint32_t rootTemplate; // 0x20, the root block's RenderGraphTemplate, or its size in an old hierarchy
    uint32_t itemTemplate; // 0x24, each item block's
    uint32_t itemCount;    // 0x28, the item count
    uint8_t unk2C[8];
};
// "Root" offsets are into the root block, "item" ones into the current item's.
struct RenderGraphHierarchyRoot
{
    RenderGraphHierarchy hierarchy; // 0x00
    uint32_t links;                 // 0x34, RenderGraphHierarchyLink addresses
    uint16_t linkCount;             // 0x38, their count
    uint8_t unk3A[2];
    uint16_t unk3C; // 0x3C
    uint8_t unk3E[2];
    uint32_t bodies;    // 0x40, RenderGraphHierarchyBody addresses
    uint16_t bodyCount; // 0x44, their count
    uint8_t unk46[0xA];
    uint32_t unk50; // 0x50
    uint32_t unk54; // 0x54
    uint32_t unk58; // 0x58
    uint8_t unk5C[4];
    uint32_t itemBytesSize;   // 0x60, the size of the item state's itemBytes
    uint32_t stateOffset;     // 0x64, the root offset of its RenderGraphHierarchyRootState
    uint32_t itemStateOffset; // 0x68, the item offset of its RenderGraphHierarchyItemState
};
struct RenderGraphHierarchyLink
{
    uint8_t unk00[0x34];
    uint32_t firstBody;  // 0x34, a RenderGraphHierarchyBody
    uint32_t secondBody; // 0x38, another
    uint8_t unk3C[4];
    uint32_t stateOffset; // 0x40, the root offset of its RenderGraphHierarchyLinkState
    uint32_t listOffset;  // 0x44, the item offset of its byte list
};
struct RenderGraphHierarchyBody
{
    uint8_t unk00[0x40];
    uint32_t node; // 0x40, its RenderGraphHierarchyNode, or 0
    uint8_t unk44[0xC];
    uint32_t wordsOffset; // 0x50, the root offset of two words
};
struct RenderGraphHierarchyNode
{
    RenderGraphHierarchy hierarchy; // 0x00
    uint32_t octreeCells;           // 0x34, its RenderGraphOctreeCell array, or 0
    uint8_t unk38[0xC];
    uint32_t shapes; // 0x44, its RenderGraphHierarchyShapes, or 0
    uint8_t unk48[8];
    uint32_t stateOffset; // 0x50, the root offset of its RenderGraphHierarchyNodeState
    uint32_t listOffset;  // 0x54, the item offset of its byte list
};
// Cell 0 is the root, so a child of 0 is none.
struct RenderGraphOctreeCell
{
    uint32_t leafAndListOffset; // 0x00, kOctreeLeaf, then the item offset of its byte list
    uint8_t unk04[0x18];
    uint16_t children[8]; // 0x1C, the children
};
static_assert(sizeof(RenderGraphOctreeCell) == 44);
struct RenderGraphHierarchyShapes
{
    uint8_t unk00[0xB];
    char version[0x11]; // 0x0B, the version
    uint8_t unk1C[0x18];
    uint32_t shapes;     // 0x34, RenderGraphHierarchyShape entries
    uint16_t shapeCount; // 0x38, their count
    uint8_t unk3A[2];
    uint32_t groups;     // 0x3C, RenderGraphHierarchyShapeGroup entries
    uint16_t groupCount; // 0x40, their count
    uint8_t unk42[2];
    uint32_t cellListLength; // 0x44, the length of each cell's byte list
    uint8_t unk48[0xC];
    uint32_t centreOffset; // 0x54, the item offset of a Vec3 and a Vec4
};
struct RenderGraphHierarchyShape
{
    uint8_t unk00[8];
    uint16_t vectorCountLessTwo; // 0x08, two fewer than its Vec4s
    uint8_t unk0A[0x1E];
    uint32_t vectorsOffset; // 0x28, the item offset of its RenderGraphHierarchyVectors
};
static_assert(sizeof(RenderGraphHierarchyShape) == 44);
struct RenderGraphHierarchyShapeGroup
{
    uint32_t unk00;
    uint32_t entries;            // 0x04, RenderGraphHierarchyGroupEntry entries
    uint16_t entryCount;         // 0x08, their count
    uint16_t vectorCountLessTwo; // 0x0A, two fewer than its Vec4s
    uint32_t stateOffset;        // 0x0C, the root offset of its RenderGraphHierarchyGroupState
    uint32_t vectorsOffset;      // 0x10, the item offset of its RenderGraphHierarchyVectors
};
struct RenderGraphHierarchyGroupEntry
{
    uint8_t unk00[0x30];
    uint32_t byteOffset; // 0x30, the root offset of a byte
};
static_assert(sizeof(RenderGraphHierarchyGroupEntry) == 52);

// The blocks an instance lays the hierarchy out in, after its .data; the root block's header comes first.
struct RenderGraphHierarchyRootHeader
{
    float unk00[3];
    uint32_t unk0C;
    uint32_t unk10;
    uint32_t rootBlock; // 0x14, the root block, after this
    uint8_t unk18[8];
};
struct RenderGraphHierarchyNodeHeader
{
    uint32_t unk00;
    uint32_t rootBlock; // 0x04, the root block, after this
    uint8_t unk08[8];
};
// The root block's first words, from its template's .data.
struct RenderGraphHierarchyBlock
{
    uint32_t itemCount;    // 0x00, the item count
    uint32_t currentIndex; // 0x04, the current item
    uint32_t currentBlock; // 0x08, its block
};
struct RenderGraphHierarchyRootState
{
    uint8_t unk00[0x10];
    Matrix44 unk10;
    Matrix44 unk50;
    uint32_t unk90;
    uint32_t unk94;
    uint8_t unk98;
    uint8_t unk99;
    uint8_t unk9A[2];
    uint32_t unk9C; // 0x9C, 12 bytes per root unk3C, after this
    uint32_t unkA0; // 0xA0, then 16 per unk3C, plus 16
    uint32_t unkA4; // 0xA4, then 8 per unk3C, plus 8
    uint32_t unkA8; // 0xA8, then the root's unk58 bytes
    uint32_t unkAC; // 0xAC, past them
};
static_assert(sizeof(RenderGraphHierarchyRootState) == 0xB0);
struct RenderGraphHierarchyLinkState
{
    uint8_t unk00;
    uint8_t unk01[3];
    float unk04[2];
    float unk0C[2];
    uint32_t unk14;
};
struct RenderGraphHierarchyItemState
{
    uint32_t unk00;
    float unk04[3];
    uint32_t unk10;
    float unk14[3];
    float unk20[3];
    uint32_t itemBytes; // 0x2C, the root's itemBytesSize bytes, after this in an old hierarchy
};
static_assert(sizeof(RenderGraphHierarchyItemState) == 48);
// Followed in an old hierarchy by what unk54 points at, 0x60 bytes in.
struct RenderGraphHierarchyNodeState
{
    uint8_t unk00[0x10];
    Matrix44 unk10;
    uint32_t unk50;
    uint32_t unk54;
};
struct RenderGraphHierarchyGroupState
{
    uint32_t unk00;
    uint32_t unk04;              // 0x04, what follows, in an old hierarchy
    uint16_t vectorCountLessTwo; // 0x08
    uint8_t unk0A[2];
    float unk0C[3];
    float unk18;
    float unk1C[3];
    uint32_t vectorsOffset; // 0x28
};
static_assert(sizeof(RenderGraphHierarchyGroupState) == 44);
struct RenderGraphHierarchyVectors
{
    float unk00;
    uint32_t vectors;     // 0x04, its Vec4s
    uint16_t vectorCount; // 0x08, their count
};
static_assert(sizeof(RenderGraphHierarchyVectors) == 12);

const RenderGraphOctreeCell* s_walkedCells = nullptr; // 0x82DC63FC, the cells being walked
uint32_t s_cellListLength = 0;                        // 0x82DC63F8, the length of each cell's byte list

// "04.05.05.0032" hierarchies keep sizes in place of templates, and their blocks' pointers are set here.
bool IsOldHierarchy(const char* version)
{
    return !std::strcmp(version, "04.05.05.0032");
}

uint8_t* CurrentItem(const RenderGraphHierarchyBlock* block)
{
    return Caff_Pointer(block->currentBlock);
}

// 0x82C4F650
void RenderGraphInstance_shared_helper_82C4F650(float* v)
{
    v[0] = 0.0f;
    v[1] = 0.0f;
}

// 0x82C4EA08
void RenderGraphInstance_shared_helper_82C4EA08(float* v)
{
    v[0] = 0.0f;
    v[1] = 0.0f;
    v[2] = 0.0f;
    v[3] = 0.0f;
}

// 0x82BC7908. Set for a leaf.
uint32_t RenderGraphInstance_shared_82BC7908(const RenderGraphOctreeCell* cell)
{
    return cell->leafAndListOffset & kOctreeLeaf;
}

// 0x82BC7918
uint32_t RenderGraphInstance_shared_helper_82BC7918(const RenderGraphOctreeCell* cell)
{
    return cell->leafAndListOffset & kOctreeOffset;
}

// 0x82BC7928. The bytes of the root block and every item block.
uint32_t RenderGraphInstance_RoundUp_helper(const RenderGraphHierarchy* hierarchy)
{
    if (IsOldHierarchy(hierarchy->version))
        return hierarchy->itemCount * hierarchy->itemTemplate + hierarchy->rootTemplate;
    const uint32_t root =
        RenderGraphInstance_shared_82BC6EC0(CaffAt<const RenderGraphTemplate>(hierarchy->rootTemplate), ".data");
    const uint32_t item =
        RenderGraphInstance_shared_82BC6EC0(CaffAt<const RenderGraphTemplate>(hierarchy->itemTemplate), ".data");
    return hierarchy->itemCount * AlignUp(item, 4) + AlignUp(root, 4);
}

// 0x82BC70F8. Makes the index-th item current; the items follow the root block's own data.
void RenderGraphInstance_shared_82BC70F8(const RenderGraphHierarchy* hierarchy, RenderGraphHierarchyBlock* block,
                                         uint32_t index)
{
    block->currentIndex = index;
    uint32_t offset;
    if (IsOldHierarchy(hierarchy->version))
    {
        offset = hierarchy->itemTemplate * index + hierarchy->rootTemplate;
    }
    else
    {
        const uint32_t root = AlignUp(
            RenderGraphInstance_shared_82BC6EC0(CaffAt<const RenderGraphTemplate>(hierarchy->rootTemplate), ".data"), 4);
        const uint32_t item = AlignUp(
            RenderGraphInstance_shared_82BC6EC0(CaffAt<const RenderGraphTemplate>(hierarchy->itemTemplate), ".data"), 4);
        offset = item * index + root;
    }
    block->currentBlock = Caff_Address(block) + offset;
}

// 0x82BC7080. Walks the cell's children and touches nothing.
void RenderGraphInstance_shared_helper_82BC7080(const RenderGraphOctreeCell* cell, bool old,
                                                RenderGraphHierarchyBlock* block)
{
    if (!cell || RenderGraphInstance_shared_82BC7908(cell))
        return;
    for (const uint16_t child : cell->children)
    {
        if (child)
            RenderGraphInstance_shared_helper_82BC7080(s_walkedCells + child, old, block);
    }
}

// 0x82BC7B20. Resets each shape group's state in the root block and clears its entries' bytes.
void RenderGraphInstance_shared_helper_82BC7B20(const RenderGraphHierarchyShapes* shapes,
                                                RenderGraphHierarchyBlock* block)
{
    uint8_t* const root = reinterpret_cast<uint8_t*>(block);
    const bool old = IsOldHierarchy(shapes->version);
    const auto* const groups = CaffAt<const RenderGraphHierarchyShapeGroup>(shapes->groups);
    for (uint32_t i = 0; i < shapes->groupCount; ++i)
    {
        const RenderGraphHierarchyShapeGroup& group = groups[i];
        auto* const state = reinterpret_cast<RenderGraphHierarchyGroupState*>(root + group.stateOffset);
        state->unk00 = group.unk00;
        if (old)
            state->unk04 = Caff_Address(state + 1);
        state->vectorCountLessTwo = group.vectorCountLessTwo;
        Vector3_Zero(state->unk0C);
        state->unk18 = 0.0f;
        Vector3_Zero(state->unk1C);
        state->vectorsOffset = group.vectorsOffset;
        const auto* const entries = CaffAt<const RenderGraphHierarchyGroupEntry>(group.entries);
        for (uint32_t j = 0; j < group.entryCount; ++j)
            root[entries[j].byteOffset] = 0;
    }
}

// 0x82BC71A8. Resets the node's state in the root block, then its shape groups'.
void RenderGraphInstance_shared_82BC71A8(const RenderGraphHierarchyNode* node, RenderGraphHierarchyBlock* block)
{
    const bool old = IsOldHierarchy(node->hierarchy.version);
    auto* const state =
        reinterpret_cast<RenderGraphHierarchyNodeState*>(reinterpret_cast<uint8_t*>(block) + node->stateOffset);
    Matrix_Identity(&state->unk10);
    state->unk50 = 0;
    if (old)
        state->unk54 = Caff_Address(reinterpret_cast<uint8_t*>(state) + 0x60);
    s_walkedCells = CaffAt<const RenderGraphOctreeCell>(node->octreeCells);
    if (s_walkedCells && !RenderGraphInstance_shared_82BC7908(s_walkedCells))
    {
        for (const uint16_t child : s_walkedCells->children)
        {
            if (child)
                RenderGraphInstance_shared_helper_82BC7080(s_walkedCells + child, old, block);
        }
    }
    if (node->shapes)
        RenderGraphInstance_shared_helper_82BC7B20(CaffAt<const RenderGraphHierarchyShapes>(node->shapes), block);
}

// 0x82BC7458. Resets the root's state, then each link's and body's.
void RenderGraphInstance_shared_helper_82BC7458(const RenderGraphHierarchyRoot* root,
                                                RenderGraphHierarchyBlock* block)
{
    uint8_t* const base = reinterpret_cast<uint8_t*>(block);
    auto* const state = reinterpret_cast<RenderGraphHierarchyRootState*>(base + root->stateOffset);
    Matrix_Identity(&state->unk10);
    Matrix_Identity(&state->unk50);
    uint8_t* const first = reinterpret_cast<uint8_t*>(state + 1);
    state->unk9C = Caff_Address(first);
    state->unk94 = 0;
    state->unk98 = 0;
    state->unk90 = root->unk54;
    state->unk99 = 0;
    uint8_t* const second = first + 12 * root->unk3C;
    state->unkA0 = Caff_Address(second);
    uint8_t* const third = second + 16 * (root->unk3C + 1);
    state->unkA4 = Caff_Address(third);
    uint8_t* const fourth = third + 8 * (root->unk3C + 1);
    state->unkA8 = Caff_Address(fourth);
    state->unkAC = Caff_Address(fourth + root->unk58);
    const auto* const links = CaffAt<const uint32_t>(root->links);
    for (uint32_t i = 0; i < root->linkCount; ++i)
    {
        const auto* const link = CaffAt<const RenderGraphHierarchyLink>(links[i]);
        auto* const linkState = reinterpret_cast<RenderGraphHierarchyLinkState*>(base + link->stateOffset);
        linkState->unk00 = 1;
        RenderGraphInstance_shared_helper_82C4F650(linkState->unk04);
        RenderGraphInstance_shared_helper_82C4F650(linkState->unk0C);
        linkState->unk14 = 0;
    }
    const auto* const bodies = CaffAt<const uint32_t>(root->bodies);
    for (uint32_t i = 0; i < root->bodyCount; ++i)
    {
        auto* const words =
            reinterpret_cast<uint32_t*>(base + CaffAt<const RenderGraphHierarchyBody>(bodies[i])->wordsOffset);
        words[0] = 0;
        words[1] = 0;
    }
}

// 0x82BC7588. Resets the root's states, then each body's node's.
void RenderGraphInstance_shared_helper_82BC7588(const RenderGraphHierarchyRoot* root,
                                                RenderGraphHierarchyBlock* block)
{
    RenderGraphInstance_shared_helper_82BC7458(root, block);
    const auto* const bodies = CaffAt<const uint32_t>(root->bodies);
    for (uint32_t i = 0; i < root->bodyCount; ++i)
    {
        const uint32_t node = CaffAt<const RenderGraphHierarchyBody>(bodies[i])->node;
        if (node)
            RenderGraphInstance_shared_82BC71A8(CaffAt<const RenderGraphHierarchyNode>(node), block);
    }
}

// 0x82BC72A0. Clears the byte list of the cell and of every cell under it in the current item.
void RenderGraphInstance_shared_helper_82BC72A0(const RenderGraphOctreeCell* cell, bool old,
                                                RenderGraphHierarchyBlock* block)
{
    if (!cell)
        return;
    auto* const list =
        reinterpret_cast<uint32_t*>(CurrentItem(block) + RenderGraphInstance_shared_helper_82BC7918(cell));
    if (old)
        *list = Caff_Address(list + 1);
    uint8_t* const bytes = Caff_Pointer(*list);
    bytes[0] = 0;
    for (uint32_t i = 0; i < s_cellListLength; ++i)
        bytes[i + 1] = 0;
    if (RenderGraphInstance_shared_82BC7908(cell))
        return;
    for (const uint16_t child : cell->children)
    {
        if (child)
            RenderGraphInstance_shared_helper_82BC72A0(s_walkedCells + child, old, block);
    }
}

// 0x82BC7C38. Zeroes the shapes' vectors in the current item; a shape's always follow it, a group's only in an
// old hierarchy.
void RenderGraphInstance_shared_helper_82BC7C38(const RenderGraphHierarchyShapes* shapes, bool old,
                                                RenderGraphHierarchyBlock* block)
{
    uint8_t* const item = CurrentItem(block);
    auto* const centre = reinterpret_cast<float*>(item + shapes->centreOffset);
    Vector3_Zero(centre);
    RenderGraphInstance_shared_helper_82C4EA08(centre + 3);
    const auto* const shapeList = CaffAt<const RenderGraphHierarchyShape>(shapes->shapes);
    for (uint32_t i = 0; i < shapes->shapeCount; ++i)
    {
        const RenderGraphHierarchyShape& shape = shapeList[i];
        auto* const vectors = reinterpret_cast<RenderGraphHierarchyVectors*>(item + shape.vectorsOffset);
        vectors->unk00 = 0.0f;
        vectors->vectors = Caff_Address(vectors + 1);
        const int32_t count = shape.vectorCountLessTwo + 2;
        auto* const values = reinterpret_cast<float*>(Caff_Pointer(vectors->vectors));
        for (int32_t j = 0; j < count; ++j)
            RenderGraphInstance_shared_helper_82C4EA08(values + 4 * j);
        vectors->vectorCount = static_cast<uint16_t>(count);
    }
    const auto* const groups = CaffAt<const RenderGraphHierarchyShapeGroup>(shapes->groups);
    for (uint32_t i = 0; i < shapes->groupCount; ++i)
    {
        const RenderGraphHierarchyShapeGroup& group = groups[i];
        auto* const vectors = reinterpret_cast<RenderGraphHierarchyVectors*>(item + group.vectorsOffset);
        vectors->unk00 = 0.0f;
        if (old)
            vectors->vectors = Caff_Address(vectors + 1);
        auto* const values = reinterpret_cast<float*>(Caff_Pointer(vectors->vectors));
        for (int32_t j = 0; j < group.vectorCountLessTwo + 2; ++j)
            RenderGraphInstance_shared_helper_82C4EA08(values + 4 * j);
        vectors->vectorCount = 0;
    }
}

// 0x82BC7DA8
void RenderGraphInstance_shared_helper_82BC7DA8(const RenderGraphHierarchyShapes* shapes,
                                                RenderGraphHierarchyBlock* block)
{
    RenderGraphInstance_shared_helper_82BC7C38(shapes, IsOldHierarchy(shapes->version), block);
}

// 0x82BC7378. Clears the node's byte lists in the current item, one byte per cell of its shapes.
void RenderGraphInstance_shared_82BC7378(const RenderGraphHierarchyNode* node, RenderGraphHierarchyBlock* block)
{
    const bool old = IsOldHierarchy(node->hierarchy.version);
    auto* const list = reinterpret_cast<uint32_t*>(CurrentItem(block) + node->listOffset);
    s_walkedCells = CaffAt<const RenderGraphOctreeCell>(node->octreeCells);
    if (old)
        *list = Caff_Address(list + 1);
    const auto* const shapes = CaffAt<const RenderGraphHierarchyShapes>(node->shapes);
    s_cellListLength = 0;
    if (shapes)
        s_cellListLength = shapes->cellListLength;
    RenderGraphInstance_shared_helper_82BC72A0(s_walkedCells, old, block);
    if (shapes)
        RenderGraphInstance_shared_helper_82BC7DA8(shapes, block);
}

// 0x82BC75F0. Resets the current item's state, and each link's byte list: a byte per cell of its two bodies.
void RenderGraphInstance_shared_helper_82BC75F0(const RenderGraphHierarchyRoot* root, bool old,
                                                RenderGraphHierarchyBlock* block)
{
    uint8_t* const item = CurrentItem(block);
    auto* const state = reinterpret_cast<RenderGraphHierarchyItemState*>(item + root->itemStateOffset);
    state->unk00 = root->unk50;
    Vector3_Zero(state->unk04);
    state->unk10 = 0;
    Vector3_Zero(state->unk14);
    Vector3_Zero(state->unk20);
    if (old)
        state->itemBytes = Caff_Address(state + 1);
    std::memset(Caff_Pointer(state->itemBytes), 0, root->itemBytesSize);
    const auto* const links = CaffAt<const uint32_t>(root->links);
    for (uint32_t i = 0; i < root->linkCount; ++i)
    {
        const auto* const link = CaffAt<const RenderGraphHierarchyLink>(links[i]);
        uint32_t count = 0;
        for (const uint32_t body : {link->firstBody, link->secondBody})
        {
            const uint32_t node = CaffAt<const RenderGraphHierarchyBody>(body)->node;
            if (!node)
                continue;
            const uint32_t shapes = CaffAt<const RenderGraphHierarchyNode>(node)->shapes;
            if (shapes)
                count += CaffAt<const RenderGraphHierarchyShapes>(shapes)->cellListLength;
        }
        auto* const list = reinterpret_cast<uint32_t*>(item + link->listOffset);
        *list = Caff_Address(list + 1);
        uint8_t* const bytes = Caff_Pointer(*list);
        bytes[0] = 0;
        for (uint32_t j = 0; j < count; ++j)
            bytes[j + 1] = 0;
    }
}

// 0x82BC7728. Resets the current item's state, then each body's node's lists in it.
void RenderGraphInstance_shared_helper_82BC7728(const RenderGraphHierarchyRoot* root,
                                                RenderGraphHierarchyBlock* block)
{
    RenderGraphInstance_shared_helper_82BC75F0(root, IsOldHierarchy(root->hierarchy.version), block);
    const auto* const bodies = CaffAt<const uint32_t>(root->bodies);
    for (uint32_t i = 0; i < root->bodyCount; ++i)
    {
        const uint32_t node = CaffAt<const RenderGraphHierarchyBody>(bodies[i])->node;
        if (node)
            RenderGraphInstance_shared_82BC7378(CaffAt<const RenderGraphHierarchyNode>(node), block);
    }
}

// 0x82BC77D0. Lays out a kind 0 hierarchy: the root block, then each item's; the Xbox fills and copies with the
// CRT's memset and memcpy.
void RenderGraphInstance_shared_helper(const RenderGraphHierarchyRoot* root, RenderGraphHierarchyBlock* block)
{
    const RenderGraphHierarchy& hierarchy = root->hierarchy;
    if (!IsOldHierarchy(hierarchy.version))
    {
        RenderGraphInstance_CopyNamedSection(CaffAt<const RenderGraphTemplate>(hierarchy.rootTemplate), ".data",
                                             memset__wrapper, memcpy_wrapper_82377318, block);
    }
    RenderGraphInstance_shared_helper_82BC7588(root, block);
    block->itemCount = hierarchy.itemCount;
    for (uint32_t i = 0; i < hierarchy.itemCount; ++i)
    {
        RenderGraphInstance_shared_82BC70F8(&hierarchy, block, i);
        if (!IsOldHierarchy(hierarchy.version))
        {
            RenderGraphInstance_CopyNamedSection(CaffAt<const RenderGraphTemplate>(hierarchy.itemTemplate), ".data",
                                                 memset__wrapper, memcpy_wrapper_82377318, CurrentItem(block));
        }
        RenderGraphInstance_shared_helper_82BC7728(root, block);
    }
    RenderGraphInstance_shared_82BC70F8(&hierarchy, block, 0);
}

// 0x82BC79E8. Lays out a kind 1 hierarchy, a lone node, the same way.
void RenderGraphInstance_shared_helper_82BC79E8(const RenderGraphHierarchyNode* node,
                                                RenderGraphHierarchyBlock* block)
{
    const RenderGraphHierarchy& hierarchy = node->hierarchy;
    if (!IsOldHierarchy(hierarchy.version))
    {
        RenderGraphInstance_CopyNamedSection(CaffAt<const RenderGraphTemplate>(hierarchy.rootTemplate), ".data",
                                             memset__wrapper, memcpy_wrapper_82377318, block);
    }
    RenderGraphInstance_shared_82BC71A8(node, block);
    block->itemCount = hierarchy.itemCount;
    for (uint32_t i = 0; i < hierarchy.itemCount; ++i)
    {
        RenderGraphInstance_shared_82BC70F8(&hierarchy, block, i);
        if (!IsOldHierarchy(hierarchy.version))
        {
            RenderGraphInstance_CopyNamedSection(CaffAt<const RenderGraphTemplate>(hierarchy.itemTemplate), ".data",
                                                 memset__wrapper, memcpy_wrapper_82377318, CurrentItem(block));
        }
        RenderGraphInstance_shared_82BC7378(node, block);
    }
    RenderGraphInstance_shared_82BC70F8(&hierarchy, block, 0);
}
} // namespace

// 0x82377348
void* memset__wrapper(void* dest, int value, size_t size)
{
    std::memset(dest, static_cast<uint8_t>(value), size);
    return dest;
}

// 0x82377318
void* memcpy_wrapper_82377318(void* dest, const void* source, size_t size)
{
    std::memcpy(dest, source, size);
    return dest;
}

const RenderGraphSectionOps g_sectionOps[3] = { // 0x82D993E8
    {nullptr, memset__wrapper, memcpy_wrapper_82377318, nullptr},
    {nullptr, memset__wrapper, memcpy_wrapper_82377318, nullptr},
    {nullptr, memset__wrapper, memcpy_wrapper_82377318, nullptr},
};

// 0x82BC6DE8. The named section's index, or -1; out gets its info, or null.
int32_t RenderGraphTemplate_Find(const RenderGraphTemplate* graphTemplate, const char* name,
                                 RenderGraphSectionInfo** out)
{
    *out = nullptr;
    const auto* const sections = CaffAt<const RenderGraphTemplateSection>(graphTemplate->sections);
    for (uint32_t i = 0; i < graphTemplate->sectionCount; ++i)
    {
        if (!std::strcmp(CaffAt<const char>(sections[i].name), name))
        {
            *out = CaffAt<RenderGraphSectionInfo>(sections[i].sectionInfo);
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

// 0x82BC6EC0. The named section's size; a missing one is read at address 0.
uint32_t RenderGraphInstance_shared_82BC6EC0(const RenderGraphTemplate* graphTemplate, const char* name)
{
    RenderGraphSectionInfo* info = nullptr;
    RenderGraphTemplate_Find(graphTemplate, name, &info);
    return info->size;
}

// 0x82BC6E70. Copies the named section to dest and records dest as its latest copy; a missing one has its
// record read from before the section table.
void RenderGraphInstance_CopyNamedSection(const RenderGraphTemplate* graphTemplate, const char* name,
                                          RenderGraphSectionFill fill, RenderGraphSectionCopy copy, void* dest)
{
    RenderGraphSectionInfo* info;
    const int32_t index = RenderGraphTemplate_Find(graphTemplate, name, &info);
    const auto* const sections = CaffAt<const RenderGraphTemplateSection>(graphTemplate->sections);
    CaffAt<RenderGraphSectionInfo>(sections[index].sectionInfo)->lastCopy = Caff_Address(dest);
    RenderGraphInstance_CopySection(info, fill, copy, dest);
}

// 0x82BC6F60. Copies the section's data, or zeroes the copy without, then sets the fixups' words. A copied
// section only has fixups when they add the copy's address.
void RenderGraphInstance_CopySection(const RenderGraphSectionInfo* info, RenderGraphSectionFill fill,
                                     RenderGraphSectionCopy copy, void* dest)
{
    if (info->source)
    {
        copy(dest, CaffAt<const void>(info->source), info->size);
        if (!info->addsAddress)
            return;
    }
    else
    {
        fill(dest, 0, info->size);
    }
    const uint32_t base = info->addsAddress ? Caff_Address(dest) : 0;
    const auto* const fixups = reinterpret_cast<const RenderGraphSectionFixup*>(info + 1);
    for (int32_t i = 0; i < info->fixupCount; ++i)
        *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(dest) + fixups[i].offset) = fixups[i].fixupValue + base;
}

// 0x82BC6EF8. Points each link's word in one section's latest copy at its target in another's.
void RenderGraphInstance_LinkSections(const RenderGraphTemplate* graphTemplate)
{
    const auto* const sections = CaffAt<const RenderGraphTemplateSection>(graphTemplate->sections);
    const auto* const links = CaffAt<const RenderGraphSectionLink>(graphTemplate->links);
    for (uint32_t i = 0; i < graphTemplate->linkCount; ++i)
    {
        const RenderGraphSectionLink& link = links[i];
        const uint32_t at = CaffAt<const RenderGraphSectionInfo>(sections[link.fromSection].sectionInfo)->lastCopy;
        const uint32_t to = CaffAt<const RenderGraphSectionInfo>(sections[link.toSection].sectionInfo)->lastCopy;
        *CaffAt<uint32_t>(at + link.fromOffset) = to + link.toOffset;
    }
}

// 0x82BC4310. What the graph's hierarchy adds after an instance's .data: its blocks and their header.
uint32_t RenderGraphInstance_RoundUp(const ModelAsset_10_54* graph)
{
    const auto* const hierarchy = CaffAt<const RenderGraphHierarchy>(graph->hierarchy);
    if (!hierarchy)
        return 0;
    if (hierarchy->kind == 0)
        return RenderGraphInstance_RoundUp_helper(hierarchy) + sizeof(RenderGraphHierarchyRootHeader);
    if (hierarchy->kind == 1)
        return RenderGraphInstance_RoundUp_helper(hierarchy) + sizeof(RenderGraphHierarchyNodeHeader);
    return 0;
}

// 0x82BC4368. Lays the graph's hierarchy, if it has one, out in the block after the instance's .data.
void RenderGraphInstance_shared(const ModelAsset_10_54* graph, RenderGraphInstanceData* data)
{
    const auto* const hierarchy = CaffAt<const RenderGraphHierarchy>(graph->hierarchy);
    if (!hierarchy)
        return;
    if (hierarchy->kind == 0)
    {
        auto* const header = CaffAt<RenderGraphHierarchyRootHeader>(data->hierarchy);
        Vector3_Zero(header->unk00);
        header->unk0C = 0;
        header->rootBlock = Caff_Address(header + 1);
        header->unk10 = 0;
        RenderGraphInstance_shared_helper(reinterpret_cast<const RenderGraphHierarchyRoot*>(hierarchy),
                                          reinterpret_cast<RenderGraphHierarchyBlock*>(header + 1));
    }
    else if (hierarchy->kind == 1)
    {
        auto* const header = CaffAt<RenderGraphHierarchyNodeHeader>(data->hierarchy);
        header->rootBlock = Caff_Address(header + 1);
        header->unk00 = 0;
        RenderGraphInstance_shared_helper_82BC79E8(reinterpret_cast<const RenderGraphHierarchyNode*>(hierarchy),
                                                   reinterpret_cast<RenderGraphHierarchyBlock*>(header + 1));
    }
}

// 0x82BC4718. The Xbox's is 0x40, 160 per emitter and 20 per colour; the port sizes its own structs.
uint32_t RenderGraphEffects_StateSize(const RenderGraphEffectsAsset* asset)
{
    return static_cast<uint32_t>(kEffectsHeaderSize + asset->emitterCount * sizeof(RenderGraphEmitter) +
                                 asset->colourCount * sizeof(RenderGraphColor));
}

// 0x82BC4738. The Xbox points the colours 0xC80 bytes per emitter on, past the 160 each takes; the port puts
// them after the emitters.
void RenderGraphEffects_InitState(const RenderGraphEffectsAsset* asset, uint8_t* data, uint8_t* targetTransforms,
                                  RenderGraphEffects* state)
{
    std::memset(state, 0, RenderGraphEffects_StateSize(asset));
    state->outputBuffer = data;
    state->emitters = reinterpret_cast<RenderGraphEmitter*>(reinterpret_cast<uint8_t*>(state) + kEffectsHeaderSize);
    state->targetTransforms = targetTransforms;
    state->asset = asset;
    state->colours = reinterpret_cast<RenderGraphColor*>(state->emitters + asset->emitterCount);
    const auto* const descs = CaffAt<const RenderGraphEmitterDesc>(asset->emitterDescs);
    for (int32_t i = 0; i < asset->emitterCount; ++i)
    {
        const RenderGraphEmitterDesc& desc = descs[i];
        RenderGraphEmitter& emitter = state->emitters[i];
        emitter.desc = &desc;
        if (desc.centresFrames)
            emitter.framePosition = 1.0f / (static_cast<float>(desc.frameCount) * 2.0f);
        emitter.frameDirection = 1;
        emitter.frameMode = desc.frameMode;
        emitter.frameSpeed = desc.frameSpeed;
        if (desc.frameCount)
            emitter.framePosition += static_cast<float>(desc.firstFrame) / static_cast<float>(desc.frameCount);
        else
            emitter.framePosition = 0.0f;
        emitter.speeds[0] = desc.speedU;
        emitter.speeds[1] = desc.speedV;
        emitter.speeds[2] = desc.uvTurnSpeed;
    }
    const auto* const colors = CaffAt<const RenderGraphColorDesc>(asset->colourDescs);
    for (int32_t i = 0; i < asset->colourCount; ++i)
    {
        RenderGraphColor& color = state->colours[i];
        color.desc = Caff_Address(&colors[i]);
        for (int c = 0; c < 4; ++c)
            color.channels[c] = &colors[i].startColour[c];
    }
}

// 0x82BC3670
void RenderGraphInstance_Create_helper(const ModelAsset_10_54* graph, RenderGraphInstanceData* data,
                                       uint32_t* effects, RenderGraphInstanceData** out)
{
    *effects = graph->effects;
    *out = data;
}

// 0x82BC3488. Fills the data's tables: textures, instanceWords words, the hierarchy, then the object bits, set but for
// objects flagged at 0x4C, and their zeroed byte table.
void RenderGraphInstance_InitInstanceTables(const ModelAsset_10_54* graph, RenderGraphInstanceData* data)
{
    RenderGraphSectionInfo* info;
    RenderGraphTemplate_Find(CaffAt<const RenderGraphTemplate>(graph->sectionTemplate), ".data", &info);
    const uint32_t size = info->size;
    auto* const textures = CaffAt<uint32_t>(data->textures);
    const auto* const graphTextures = CaffAt<const uint32_t>(graph->textures);
    for (uint32_t i = 0; i < static_cast<uint32_t>(graph->textureCount); ++i)
        textures[i] = graphTextures[i];
    auto* const words = CaffAt<uint32_t>(data->words);
    const auto* const graphWords = CaffAt<const uint32_t>(graph->instanceWords);
    for (uint32_t i = 0; i < graph->instanceWordCount; ++i)
        words[i] = graphWords[i];
    if (graph->hierarchy)
    {
        data->hierarchy = Caff_Address(data) + AlignUp(size, 16);
        RenderGraphInstance_shared(graph, data);
    }
    else
    {
        data->hierarchy = 0;
    }
    if (graph->objectBitsSize)
    {
        const auto* const table = CaffAt<const RenderGraphObjects>(graph->objects);
        for (int32_t slot = 0; slot < 2; ++slot)
        {
            std::memset(Caff_Pointer(data->objectBits[slot]), 0xFF, graph->objectBitsSize);
            const auto* const objects = CaffAt<const RenderGraphObject>(table->objects);
            for (uint32_t i = 0; i < table->objectCount; ++i)
            {
                if (objects[i].startsHidden)
                    RenderGraphInstance_util(&objects[i], false, data, slot);
            }
        }
        std::memset(Caff_Pointer(data->unk18), 0, graph->objectBitsSize);
    }
    else
    {
        data->objectBits[0] = 0;
        data->objectBits[1] = 0;
        data->unk18 = 0;
    }
    if (graph->lodListCount)
    {
        for (int32_t slot = 0; slot < 2; ++slot)
            RenderGraphInstance_util_82BC3C08(graph, data, slot);
    }
    if (graph->unk78)
        std::memset(Caff_Pointer(data->unk1C), 0xFF, graph->unk78);
    else
        data->unk1C = 0;
    data->unk3C = 0;
}

// 0x82BC3710. For each pair opcode 67 lists, the second slot takes the first's texture when that has no packed
// mip tail or one level, then a second texture with other levels takes the first's.
void RenderGraphInstance_PairStreamedTextures(const ModelAsset_10_54* graph, RenderGraphInstanceData* data)
{
    uint32_t* const textures = CaffAt<uint32_t>(data->textures);
    const auto* op = CaffAt<const uint8_t>(CaffAt<const RenderStateProgram>(graph->statePrograms)->ops);
    for (; op[2] != kOpEnd; op += *reinterpret_cast<const uint16_t*>(op))
    {
        if (op[2] != kOpPairTextures)
            continue;
        const uint16_t count = *reinterpret_cast<const uint16_t*>(op + 8);
        const auto* pair = reinterpret_cast<const uint32_t*>(op + 12);
        for (uint32_t i = 0; i < count; ++i, pair += 3)
        {
            const uint32_t from = textures[pair[0]];
            if (!from)
                continue;
            const auto* const source = CaffAt<const TextureAsset>(from);
            if (!RenderGraphInstance_MipTailBaseLevel(source->width, source->height, 0) || source->levelCount == 1)
                textures[pair[1]] = from;
            if (!textures[pair[1]])
                continue;
            auto* const texture = CaffAt<TextureAsset>(textures[pair[1]]);
            if (texture->levelCount != source->levelCount)
                TextureResource_TakeMipLevels(texture, source);
        }
    }
}

// 0x82BC3848. Builds an instance's own declarations, vertex shaders and buffer headers, then its buffer sets.
void RenderGraphInstance_CreateInstanceResources(RenderResources* resources)
{
    const auto* const declarationSlots = CaffAt<const uint32_t>(resources->declarationSlots);
    const auto* const elements = CaffAt<const uint32_t>(resources->declarationElements);
    for (int32_t i = 0; i < resources->declarationCount; ++i)
    {
        D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(CaffAt<const void>(elements[i]));
        *CaffAt<uint32_t>(declarationSlots[i]) = Caff_Address(declaration);
    }
    const auto* const vertexSlots = CaffAt<const uint32_t>(resources->vertexShaderSlots);
    const auto* const vertexCode = CaffAt<const uint32_t>(resources->vertexShaderCode);
    for (int32_t i = 0; i < resources->vertexShaderCount; ++i)
        D3DVertexShader_Init(CaffAt<void>(*CaffAt<const uint32_t>(vertexSlots[i])), CaffAt<const void>(vertexCode[i]));
    const auto* const vertexBuffers = CaffAt<const RenderResourcesVertexBuffer>(resources->vertexBuffers);
    const auto* const vertexFlags = CaffAt<const uint8_t>(resources->vertexBufferUsages);
    for (int32_t i = 0; i < resources->vertexBufferCount; ++i)
    {
        const RenderResourcesVertexBuffer& buffer = vertexBuffers[i];
        Common_util_827E2BD8(buffer.length, vertexFlags[i] != 1 ? 0 : 4, 0, buffer.baseOffset,
                             CaffAt<D3DVertexBuffer>(*CaffAt<const uint32_t>(buffer.bufferSlot)));
    }
    const auto* const indexBuffers = CaffAt<const RenderResourcesIndexBuffer>(resources->indexBuffers);
    for (int32_t i = 0; i < resources->indexBufferCount; ++i)
    {
        const RenderResourcesIndexBuffer& buffer = indexBuffers[i];
        Common_util_827E2C70(buffer.length, 0, buffer.format, 0, buffer.baseOffset, CaffAt<D3DIndexBuffer>(buffer.buffer));
    }
    auto* const sets = CaffAt<RenderResourcesBufferSet>(resources->bufferSets);
    for (int32_t i = 0; i < resources->bufferSetCount; ++i)
    {
        RenderResourcesBufferSet& set = sets[i];
        const auto* const buffers = CaffAt<const uint32_t>(set.buffers);
        for (int32_t j = 0; j < set.bufferCount; ++j)
        {
            const uint32_t buffer = buffers[2 * j];
            const uint32_t baseOffset = buffers[2 * j + 1];
            if (set.isVertexSet == 0)
                Common_util_827E2C70(set.bufferLength, 0, kD3dIndex32, 0, baseOffset, CaffAt<D3DIndexBuffer>(buffer));
            else if (set.isVertexSet == 1)
                Common_util_827E2BD8(set.bufferLength, 0, 0, baseOffset, CaffAt<D3DVertexBuffer>(buffer));
        }
        set.currentBuffer = 0;
        // The Xbox's divide doesn't trap on a set without buffers.
        set.nextBuffer = set.bufferCount ? 1 % set.bufferCount : 0;
    }
}

// 0x82BC3A98. Copies the three sections into the data's blocks and links them, then builds the data's
// resources and tables.
void RenderGraphInstance_InitInstanceData(const ModelAsset_10_54* graph, RenderGraphInstanceData* data,
                                          const RenderGraphSectionOps* ops)
{
    const auto* const graphTemplate = CaffAt<const RenderGraphTemplate>(graph->sectionTemplate);
    if (data)
    {
        const uint32_t gpu = data->gpuSection;
        const uint32_t gpuCached = data->gpuCachedSection;
        RenderGraphInstance_CopyNamedSection(graphTemplate, ".data", ops[0].fill, ops[0].copy, data);
        data->gpuSection = gpu;
        data->gpuCachedSection = gpuCached;
        if (gpu)
            RenderGraphInstance_CopyNamedSection(graphTemplate, ".gpu", ops[1].fill, ops[1].copy, Caff_Pointer(gpu));
        if (data->gpuCachedSection)
        {
            RenderGraphInstance_CopyNamedSection(graphTemplate, ".gpucached", ops[2].fill, ops[2].copy,
                                                 Caff_Pointer(data->gpuCachedSection));
        }
    }
    RenderGraphInstance_LinkSections(graphTemplate);
    RenderGraphInstance_CreateInstanceResources(
        reinterpret_cast<RenderResources*>(reinterpret_cast<uint8_t*>(data) + graph->instanceResourcesOffset));
    RenderGraphInstance_InitInstanceTables(graph, data);
    RenderGraphInstance_PairStreamedTextures(graph, data);
}

// 0x82377528. The data comes from the heap block with room for the hierarchy, its .gpu and .gpucached copies
// from the physical ones; out is left alone without a .data.
void RenderGraphInstance_CreateInstanceData(const ModelAsset_10_54* graph, RenderGraphInstanceData** out,
                                            ModelInstanceMemory* memory)
{
    const auto* const graphTemplate = CaffAt<const RenderGraphTemplate>(graph->sectionTemplate);
    RenderGraphSectionInfo* info;
    RenderGraphTemplate_Find(graphTemplate, ".data", &info);
    if (info && info->size)
    {
        const uint32_t size = RenderGraphInstance_RoundUp(graph) + AlignUp(info->size, 16);
        uint8_t* const block = memory->heapCursor;
        memory->heapCursor = block + size;
        memory->heapUsed += size;
        *out = reinterpret_cast<RenderGraphInstanceData*>(block);
        RenderGraphTemplate_Find(graphTemplate, ".gpu", &info);
        if (info && info->size)
        {
            uint8_t* const cursor = memory->gpuCursor;
            memory->gpuUsed += info->size;
            memory->gpuCursor = cursor + AlignUp(info->size, info->alignment);
            (*out)->gpuSection = Caff_Address(cursor);
        }
        RenderGraphTemplate_Find(graphTemplate, ".gpucached", &info);
        if (info && info->size)
        {
            uint8_t* const cursor = memory->cachedCursor;
            memory->cachedUsed += info->size;
            memory->cachedCursor = cursor + AlignUp(info->size, info->alignment);
            (*out)->gpuCachedSection = Caff_Address(cursor);
        }
    }
    RenderGraphInstance_InitInstanceData(graph, *out, g_sectionOps);
}

// 0x82377380. Adds the data, its hierarchy and its sections to what the instance's memory needs. The Xbox's
// alignment maximum tests an unsigned difference, never negative, so the alignments stay as they were.
void RenderGraphInstance_Measure(const ModelAsset_10_54* graph, ModelInstanceMemory* memory)
{
    const auto* const graphTemplate = CaffAt<const RenderGraphTemplate>(graph->sectionTemplate);
    RenderGraphSectionInfo* info;
    RenderGraphTemplate_Find(graphTemplate, ".data", &info);
    if (!info || !info->size)
        return;
    memory->heapSize += RenderGraphInstance_RoundUp(graph) + AlignUp(info->size, 16);
    RenderGraphTemplate_Find(graphTemplate, ".gpu", &info);
    if (info && info->size)
        memory->gpuSize += AlignUp(info->size, info->alignment);
    RenderGraphTemplate_Find(graphTemplate, ".gpucached", &info);
    if (info && info->size)
        memory->cachedSize += AlignUp(info->size, info->alignment);
}

// 0x82376F68. Takes the instance from the heap block, then its data and its effects state; the Xbox's
// instance is 480 bytes.
RenderGraphInstance* RenderGraphInstance_Create(const uint32_t* chunk, ModelInstanceMemory* memory, void* chunk23,
                                                void* vertexData)
{
    constexpr uint32_t kSize = AlignUp(sizeof(RenderGraphInstance), 16);
    auto* const instance = reinterpret_cast<RenderGraphInstance*>(memory->heapCursor);
    memory->heapCursor += kSize;
    memory->heapUsed += kSize;
    instance->graph = CaffAt<const ModelAsset_10_54>(chunk[0]);
    RenderGraphInstance_CreateInstanceData(instance->graph, &instance->graphData, memory);
    instance->effectsAsset = 0;
    instance->effects = nullptr;
    RenderGraphInstanceData* data;
    RenderGraphInstance_Create_helper(instance->graph, instance->graphData, &instance->effectsAsset, &data);
    if (instance->effectsAsset)
    {
        const auto* const effects = CaffAt<const RenderGraphEffectsAsset>(instance->effectsAsset);
        const uint32_t size = AlignUp(RenderGraphEffects_StateSize(effects), 16);
        auto* const state = reinterpret_cast<RenderGraphEffects*>(memory->heapCursor);
        memory->heapCursor += size;
        memory->heapUsed += size;
        instance->effects = state;
        RenderGraphEffects_InitState(effects, reinterpret_cast<uint8_t*>(data), nullptr, state);
    }
    instance->vertexData = vertexData;
    instance->passes = chunk23;
    instance->objectFilters = chunk[1];
    instance->flags &= 0xCFFFFFFF;
    for (float& value : instance->tint)
        value = 1.0f;
    for (float(&row)[4] : instance->slotColourHsl)
    {
        for (float& value : row)
            value = 1.0f;
    }
    for (float& value : instance->backgroundTint)
        value = 1.0f;
    RenderGraphInstance_shared(instance->graph, instance->graphData);
    instance->flags = (instance->flags & 0x73FFFFFF) | 0x08000000;
    return instance;
}
