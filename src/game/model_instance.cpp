#include "game/model_instance.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <new>

#include "core/allocator.h"
#include "core/asset_id.h"
#include "core/asset_key.h"
#include "core/bit_array.h"
#include "core/block_pool.h"
#include "core/caff.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/recursive_lock.h"
#include "core/string_util.h"
#include "core/vector_constants.h"
#include "game/anim_clip.h"
#include "game/anim_layers.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/fur.h"
#include "game/game_main.h"
#include "game/global_shaders.h"
#include "game/gpu_particles.h"
#include "game/graphics_quality.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_textures.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/render_frame.h"
#include "game/render_graph.h"
#include "game/session.h"
#include "game/world_clock.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "platform/platform.h"

float g_membraneWindStrength = 5.0f; // 0x82D9BB60
float g_membraneWindJitter = 0.3f; // 0x82D9BB64
float g_membraneGravity = 2.5f; // 0x82D9BB68
MembraneWind g_membraneWind = {{0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, 0.5f, 0.0f, 0.5f, 0.6f, {}, 0}; // 0x82D9BB90
D3DVertexShader* g_membraneSimulationVertexShader; // 0x82E18284
D3DVertexShader* g_membraneMatrixVertexShader; // 0x82E18288
D3DPixelShader* g_membraneDummyPixelShader; // 0x82E1828C
TextureAsset* g_membraneNoiseAsset; // 0x82E18290
D3DTexture* g_membraneNoiseTexture; // 0x82E18294
// 0x82CED9C0, its initializer.
AssetId g_trophyHouseModel = // 0x82E1B920
    AssetId_FromName("aid_model_banjox_background_showdowntown_showdowntownreferences_mainfeatures_trophyhouse", 0);
// 0x82CED9F8, its initializer.
AssetId g_goldTtHouseModel = // 0x82E1B924
    AssetId_FromName("aid_model_banjoxdlc_background_showdowntown_references_goldtthouse", 0);

namespace
{
constexpr uint32_t kFreedMarker = 0xD00DD00D;
constexpr uintptr_t kSmallestBlock = 0x1000; // smaller values aren't heap blocks
constexpr uint32_t kBoxesHeaderSize = 16;
// Chunk 5: a box's low corner at 0x28 and high one at 0x34, then a second box at 0x40 and 0x4C.
constexpr int kModelBoundsSlot = 5;

constexpr uint32_t AlignUp16(uint32_t value)
{
    return (value + 15) & ~15u;
}

// Takes count items from the heap block, rounded up to 16 bytes.
template <typename T>
T* TakeHeap(ModelInstanceMemory* memory, int32_t count)
{
    const uint32_t size = AlignUp16(static_cast<uint32_t>(count) * static_cast<uint32_t>(sizeof(T)));
    T* const items = reinterpret_cast<T*>(memory->heapCursor);
    memory->heapCursor += size;
    memory->heapUsed += size;
    return items;
}

// The first player's flag that swaps the trophy house for the DLC's.
constexpr uint32_t kFlagHouseSwap = 0x9D * 8 + 3;

// With a session player whose flag is set, the trophy house's id gives the DLC house's.
const AssetId* SwappedModel(const AssetId* id)
{
    if (g_loadedDlcCount <= 0 || !g_session.hasFirstPlayer)
        return id;
    const ProfileVolatileData* const flags = g_session.players[0]->flags;
    if (!(flags->data[kFlagHouseSwap >> 3] & (1 << (kFlagHouseSwap & 7))))
        return id;
    return Movie_SameAsset(&g_trophyHouseModel, id) ? &g_goldTtHouseModel : id;
}

// The no-op at 0x824E3AD0, as the slots' event callbacks.
void IgnoreEvent(const AnimMixEvent*, int32_t, float, void*, int32_t)
{
}
void IgnoreEventLeave(const AnimMixEvent*, int32_t, float, void*)
{
}

void FreePhysical(void* block)
{
    if (block)
        platform::PhysicalFree(block);
}

// With a world that has an effect manager, it frees the effects; otherwise the array is freed here.
void FreeEffects(ModelInstanceEffects& effects)
{
    GameWorld* world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!world)
        return;
    if (world->effectManager && effects.effectCount)
    {
        EffectManager_DestroyEffectArray(world->effectManager, effects.effects, effects.effectCount);
    }
    else if (effects.effects)
    {
        if (reinterpret_cast<uintptr_t>(effects.effects) > kSmallestBlock)
            Mem_Free(effects.effects);
    }
    else
    {
        effects.unk00 = kFreedMarker;
        effects.unk04 = kFreedMarker;
        effects.unk0C = kFreedMarker;
        effects.unk14 = kFreedMarker;
        return;
    }
    effects.effectCount = 0;
    effects.effects = nullptr;
    effects.unk00 = kFreedMarker;
    effects.unk04 = kFreedMarker;
    effects.unk0C = kFreedMarker;
    effects.unk14 = kFreedMarker;
}
} // namespace

// 0x822E2B18. Sets the tint's pulse strength, pulsing every seconds when pulse is set, else steady; once clears it
// after the next update.
void ModelInstance_SetGlow(ModelInstance* instance, float strength, float seconds, int32_t once, int32_t pulse)
{
    if (instance->pulseStrength == 0.0f)
        instance->pulsePosition = 0.0f;
    instance->pulseStrength = strength;
    if (pulse)
    {
        instance->pulsePeriod = seconds;
        instance->isPulsing = 1;
        instance->tintPulses = 1;
    }
    else
    {
        instance->pulsePeriod = 0.0f;
        instance->isPulsing = 0;
        instance->tintPulses = 0;
    }
    instance->pulseUpdatesLeft = once ? 1 : -1;
}

// 0x823771C8. Stores the colour as hue, saturation and lightness, each from 0 to 1.
void RenderGraphInstance_SetTint(RenderGraphInstance* instance, int32_t slot, float r, float g, float b)
{
    float low = r >= g ? g : r;
    if (low >= b)
        low = b;
    float high = r <= g ? g : r;
    if (high <= b)
        high = b;

    float hue = 0.0f;
    if (low != high)
    {
        const float range = high - low;
        if (high == r)
        {
            hue = (g - b) / range * 0.16666667f;
            if (g < b)
                hue += 1.0f;
        }
        else if (high == g)
        {
            hue = (b - r) / range * 0.16666667f + 0.33333334f;
        }
        else
        {
            hue = (r - g) / range * 0.16666667f + 0.66666669f;
        }
    }

    const float sum = high + low;
    const float lightness = sum * 0.5f;
    float saturation;
    if (low == high || lightness == 0.0f)
        saturation = 0.0f;
    else if (lightness > 0.5f)
        saturation = (high - low) / (2.0f - sum);
    else
        saturation = (high - low) / sum;

    instance->slotColourHsl[slot][0] = hue;
    instance->slotColourHsl[slot][1] = saturation;
    instance->slotColourHsl[slot][2] = lightness;
    instance->slotColourHsl[slot][3] = lightness;
    instance->lastColour[0] = r;
    instance->lastColour[1] = g;
    instance->lastColour[2] = b;
    instance->lastColour[3] = b;
}

// 0x82377848. Turns the colour into hue (in degrees), saturation and value, scales the value and turns it back.
void ColorRGB_ScaleHSVValue(float* rgb, float scale)
{
    const float r = rgb[0];
    const float g = rgb[1];
    const float b = rgb[2];
    float low = r - g >= 0.0f ? g : r;
    float high = r - g >= 0.0f ? r : g;
    low = low - b >= 0.0f ? b : low;
    high = high - b >= 0.0f ? high : b;

    float hue;
    float saturation;
    if (high == 0.0f)
    {
        saturation = 0.0f;
        hue = -1.0f;
    }
    else
    {
        const float range = high - low;
        saturation = range / high;
        if (range == 0.0f)
        {
            hue = 0.0f;
        }
        else
        {
            if (r == high)
                hue = (g - b) / range;
            else if (g == high)
                hue = (b - r) / range + 2.0f;
            else
                hue = (r - g) / range + 4.0f;
            hue *= 60.0f;
            if (hue < 0.0f)
                hue += 360.0f;
        }
    }

    const float value = high * scale;
    if (saturation == 0.0f)
    {
        rgb[0] = value;
        rgb[1] = value;
        rgb[2] = value;
        return;
    }

    const float sector = hue * 0.016666668f;
    int32_t index = static_cast<int32_t>(sector);
    if (static_cast<float>(index) > sector)
        --index;
    const float fraction = sector - static_cast<float>(static_cast<uint32_t>(index));
    const float p = (1.0f - saturation) * value;
    const float q = -(fraction * saturation - 1.0f) * value;
    const float t = -((1.0f - fraction) * saturation - 1.0f) * value;
    switch (index)
    {
    case 0:
        rgb[0] = value;
        rgb[1] = t;
        rgb[2] = p;
        break;
    case 1:
        rgb[0] = q;
        rgb[1] = value;
        rgb[2] = p;
        break;
    case 2:
        rgb[0] = p;
        rgb[1] = value;
        rgb[2] = t;
        break;
    case 3:
        rgb[0] = p;
        rgb[1] = q;
        rgb[2] = value;
        break;
    case 4:
        rgb[0] = t;
        rgb[1] = p;
        rgb[2] = value;
        break;
    default:
        rgb[0] = value;
        rgb[1] = p;
        rgb[2] = q;
        break;
    }
}

// 0x822E8338
void ModelObjectState_UpdateShownObjects(ModelObjectState* block, int32_t slot)
{
    ModelObjectValueSlots* const slots = block->objectValues;
    if (!slots || !slots->slotChanged[slot])
        return;
    RenderGraphInstance_FilterObjects(block->renderGraph, slots->slotValues[slot], slot);
    RenderGraphInstanceData_ResetLods(block->renderGraph->graph, block->renderGraph->graphData, slot);
    block->objectValues->slotChanged[slot] = 0;
}

// 0x823770C8. Sets each graph object's slot bit when every value its filter picks matches values' nibble.
void RenderGraphInstance_FilterObjects(RenderGraphInstance* instance, const uint8_t* values, int32_t slot)
{
    if (!instance->objectFilters)
        return;
    const auto* table = reinterpret_cast<const RenderGraphObjects*>(Caff_Pointer(instance->graph->objects));
    const auto* filters = reinterpret_cast<const RenderGraphObjectFilter*>(Caff_Pointer(instance->objectFilters));
    const auto* objects = reinterpret_cast<const RenderGraphObject*>(Caff_Pointer(table->objects));
    const int32_t count = static_cast<int32_t>(table->objectCount);
    for (int32_t i = 0; i < count; ++i)
    {
        const RenderGraphObjectFilter& filter = filters[i];
        bool match = true;
        for (int value = 0; value < 32 && match; ++value)
        {
            if (filter.testedValues & (1u << value))
                match = ((values[value / 2] >> ((value & 1) * 4)) & 0xF) == filter.wantedValues[value];
        }
        RenderGraphInstanceData_SetObjectShown(&objects[i], match, instance->graphData, slot);
    }
}

// 0x82BC3BE8
void RenderGraphInstanceData_SetObjectShown(const RenderGraphObject* object, bool set, RenderGraphInstanceData* data, int32_t slot)
{
    if (set)
        BitArray_Set(Caff_Pointer(data->objectBits[slot]), object->bitIndex);
    else
        BitArray_Clear(Caff_Pointer(data->objectBits[slot]), object->bitIndex);
}

// 0x82BC3C08. Clears the slot's bits for every listed graph object, its lodLevels to -1 and its objectBytes block.
void RenderGraphInstanceData_ResetLods(const RenderGraph* graph, RenderGraphInstanceData* data, int32_t slot)
{
    if (!graph->lodListCount)
        return;
    const auto* entries = reinterpret_cast<const ModelLodList*>(Caff_Pointer(graph->lodLists));
    for (uint32_t i = 0; i < graph->lodListCount; ++i)
    {
        const auto* lists = reinterpret_cast<const ModelLodLevel*>(Caff_Pointer(entries[i].levels));
        for (uint32_t j = 0; j < entries[i].levelCount; ++j)
        {
            const auto* objects = reinterpret_cast<const uint32_t*>(Caff_Pointer(lists[j].objects));
            for (uint32_t k = 0; k < lists[j].objectCount; ++k)
            {
                const auto* object = reinterpret_cast<const uint32_t*>(Caff_Pointer(objects[k]));
                BitArray_Clear(Caff_Pointer(data->objectBits[slot]), object[2]);
            }
        }
    }
    auto* const words = reinterpret_cast<int32_t*>(Caff_Pointer(data->lodLevels[slot]));
    for (uint32_t i = 0; i < graph->lodListCount; ++i)
        words[i] = -1;
    const auto* table = reinterpret_cast<const RenderGraphObjects*>(Caff_Pointer(graph->objects));
    if (table && table->objectCount)
        std::memset(Caff_Pointer(data->objectBytes[slot]), 0, table->objectCount);
}

// 0x822E82C0
void ModelObjectState_SelectLods(ModelObjectState* block, int32_t slot, const Matrix44* matrix, const Matrix44* matrix2,
                        float scale, uint32_t lowest, uint32_t highest)
{
    constexpr float kScale = 1.0f; // flt_82000C1C
    constexpr float kBias = 0.0f;  // flt_82000C20
    RenderGraphInstance* const instance = block->renderGraph;
    RenderGraphInstanceData_SelectLods(instance->graph, instance->graphData, matrix, matrix2, lowest, highest, slot, kScale,
                                kBias);
    if (RenderGraph_GetFlags(instance->graph) & 8)
        RenderGraphInstance_PickFurLayerCount(instance, matrix, matrix2, scale);
}

// 0x82377D48. ModelObjectState_SelectLods for a graph instance with no block.
void RenderGraphInstance_SelectLods(RenderGraphInstance* instance, int32_t slot, const Matrix44* matrix,
                             const Matrix44* matrix2, float scale, uint32_t lowest, uint32_t highest)
{
    constexpr float kScale = 1.0f; // flt_82000C1C
    constexpr float kBias = 0.0f;  // flt_82000C20
    RenderGraphInstanceData_SelectLods(instance->graph, instance->graphData, matrix, matrix2, lowest, highest, slot, kScale,
                                kBias);
    if (RenderGraph_GetFlags(instance->graph) & 8)
        RenderGraphInstance_PickFurLayerCount(instance, matrix, matrix2, scale);
}

// 0x82263410
uint32_t RenderGraph_GetFlags(const RenderGraph* graph)
{
    return graph->flags;
}

// 0x829FB598. The point through the matrix, as a row vector.
void Matrix_TransformPoint(const Matrix44* matrix, const float* point, float* out)
{
    const Matrix44& m = *matrix;
    out[1] = m.r[2].y * point[2] + (m.r[0].y * point[0] + m.r[1].y * point[1]) + m.r[3].y;
    out[2] = m.r[2].z * point[2] + (m.r[0].z * point[0] + m.r[1].z * point[1]) + m.r[3].z;
    out[0] = m.r[0].x * point[0] + (m.r[1].x * point[1] + m.r[2].x * point[2]) + m.r[3].x;
}

// 0x829FBB18
float Vector3_Length(const float* v)
{
    return Math_Sqrt(v[2] * v[2] + (v[0] * v[0] + v[1] * v[1]));
}

// 0x82BC3F98. For each of the graph's points, the depth through the matrices (scaled, plus bias) picks the last level
// from lowest to highest whose distance it reaches; the blend runs on to the next level's distance.
bool RenderGraphInstanceData_SelectLods(const RenderGraph* graph, RenderGraphInstanceData* data, const Matrix44* matrix,
                                 const Matrix44* matrix2, uint32_t lowest, uint32_t highest, int32_t slot, float scale,
                                 float bias)
{
    constexpr float kNoBlend = 0.0f; // flt_820062F8
    bool changed = false;
    if (!graph->lodListCount || !data->objectBits[slot])
        return false;
    const float stretch = g_graphicsQuality.detailDistance; // port only
    scale = stretch > 0.0f ? scale / stretch : 0.0f;
    Matrix44 m;
    Matrix_MultiplyReversed(matrix, matrix2, &m);
    const auto* entries = reinterpret_cast<const ModelLodList*>(Caff_Pointer(graph->lodLists));
    for (uint32_t i = 0; i < graph->lodListCount; ++i)
    {
        const ModelLodList& entry = entries[i];
        float point[3];
        Matrix_TransformPoint(&m, entry.centre, point);
        float axis[3];
        Vector3_Set(axis, m.r[0].z, m.r[1].z, m.r[2].z);
        const float depth = std::fabs(point[2]);
        const float distance = depth * scale / Vector3_Length(axis) + bias;

        const auto* levels = reinterpret_cast<const ModelLodLevel*>(Caff_Pointer(entry.levels));
        const uint32_t last = std::min(entry.levelCount - 1, highest);
        uint32_t level = std::min(last, lowest);
        for (uint32_t j = level; j <= last && !(levels[j].startDistance > distance); ++j)
            level = j;

        const auto* current = reinterpret_cast<const uint32_t*>(Caff_Pointer(data->lodLevels[slot]));
        if (level != current[i])
        {
            changed = true;
            RenderGraphInstanceData_SetLodLevel(graph, data, i, level, slot);
        }
        float blend = kNoBlend;
        if (level + 1 < entry.levelCount)
            blend = (distance - levels[level].startDistance) / (levels[level + 1].startDistance - levels[level].startDistance);
        RenderGraphInstanceData_SetLodBlend(graph, data, i, level, blend, slot);
    }
    return changed;
}

// 0x82BC3D40. Clears the slot's bits and bytes for the entry's old level's objects, then sets the new level's bits.
void RenderGraphInstanceData_SetLodLevel(const RenderGraph* graph, RenderGraphInstanceData* data, uint32_t index,
                                        uint32_t level, int32_t slot)
{
    const ModelLodList& entry =
        reinterpret_cast<const ModelLodList*>(Caff_Pointer(graph->lodLists))[index];
    const auto* levels = reinterpret_cast<const ModelLodLevel*>(Caff_Pointer(entry.levels));
    auto* const current = reinterpret_cast<uint32_t*>(Caff_Pointer(data->lodLevels[slot]));
    if (current[index] < entry.levelCount)
    {
        const ModelLodLevel& old = levels[current[index]];
        const auto* objects = reinterpret_cast<const uint32_t*>(Caff_Pointer(old.objects));
        for (uint32_t i = 0; i < old.objectCount; ++i)
        {
            const uint32_t bit = reinterpret_cast<const RenderGraphObject*>(Caff_Pointer(objects[i]))->bitIndex;
            BitArray_Clear(Caff_Pointer(data->objectBits[slot]), bit);
            Caff_Pointer(data->objectBytes[slot])[bit] = 0;
        }
    }
    current[index] = level;
    const ModelLodLevel& next = levels[level];
    const auto* objects = reinterpret_cast<const uint32_t*>(Caff_Pointer(next.objects));
    for (uint32_t i = 0; i < next.objectCount; ++i)
        BitArray_Set(Caff_Pointer(data->objectBits[slot]),
                     reinterpret_cast<const RenderGraphObject*>(Caff_Pointer(objects[i]))->bitIndex);
}

// 0x82BC3E50. The level's value, blended towards the next level's when both have one, into its objects' bytes.
void RenderGraphInstanceData_SetLodBlend(const RenderGraph* graph, RenderGraphInstanceData* data, uint32_t index,
                                        uint32_t level, float blend, int32_t slot)
{
    constexpr float kOne = 1.0f;        // flt_82000C1C
    constexpr float kStep = 18.142857f; // flt_820CA628
    const ModelLodList& entry =
        reinterpret_cast<const ModelLodList*>(Caff_Pointer(graph->lodLists))[index];
    const auto* levels = reinterpret_cast<const ModelLodLevel*>(Caff_Pointer(entry.levels));
    const ModelLodLevel& current = levels[level];
    if (!current.objectBlend)
        return;
    float value = static_cast<float>(current.objectBlend);
    if (level + 1 < entry.levelCount && levels[level + 1].objectBlend)
        value = (static_cast<float>(levels[level + 1].objectBlend) - value) * blend + value;
    if (!current.objectCount)
        return;
    const auto byte = static_cast<uint8_t>(static_cast<int64_t>((value - kOne) * kStep + kOne));
    const auto* objects = reinterpret_cast<const uint32_t*>(Caff_Pointer(current.objects));
    for (uint32_t i = 0; i < current.objectCount; ++i)
        Caff_Pointer(data->objectBytes[slot])[reinterpret_cast<const RenderGraphObject*>(Caff_Pointer(objects[i]))->bitIndex] =
            byte;
}

// 0x82377DC0. The draw settings' pass count from the origin's depth through the matrices: 16 at none, down to 0 at
// scale, held to 12.
void RenderGraphInstance_PickFurLayerCount(RenderGraphInstance* instance, const Matrix44* matrix, const Matrix44* matrix2,
                                 float scale)
{
    constexpr float kZero = 0.0f;   // flt_82000C20
    constexpr float kOne = 1.0f;    // flt_82000C1C
    constexpr double kOneD = 1.0;   // dbl_82109838
    constexpr double kPasses = 16.0; // dbl_82109860
    constexpr int32_t kMaxPasses = 12;
    // v77 is zero (kVecZero), so the Xbox's transform of it through matrix2 is matrix2's row 3.
    const Vec4& p = matrix2->r[3];
    const Matrix44& m = *matrix;
    const float z = m.r[0].z * p.x + (m.r[1].z * p.y + (m.r[2].z * p.z + m.r[3].z));
    if (Fur_IsFull())
    {
        instance->passCount = Fur_LayerCount(std::fabs(z));
        return;
    }
    float depth = std::fabs(z) / scale;
    depth = depth >= 0.0f ? depth : kZero;
    depth = depth - kOne >= 0.0f ? kOne : depth;
    const auto passes = static_cast<int32_t>((kOneD - depth) * kPasses);
    instance->passCount = passes < kMaxPasses ? passes : kMaxPasses;
}

// 0x822E2588. While the current world's renderer has the worker devices out, the free waits three frames; else it's now.
void DelayedRelease_Schedule(ModelInstance* instance)
{
    constexpr int32_t kFramesToWait = 3;
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    const WorldRenderer* const renderer = world ? world->renderer : nullptr;
    if (!world || !renderer || renderer->holdsDevices)
    {
        DelayedRelease_Free(instance);
        return;
    }
    const DelayedRelease entry{instance, kFramesToWait};
    std::memcpy(InlineArray_Push(&g_delayedReleases), &entry, g_delayedReleases.elementSize);
}

// 0x822E23A0. Frees what the instance owns, attachments first; the instance's own block isn't freed.
void DelayedRelease_Free(ModelInstance* instance)
{
    RenderGraphInstance* const graph = instance->renderGraph;
    graph->graph = nullptr;
    graph->graphData = nullptr;
    graph->effectsAsset = 0;
    graph->effects = nullptr;
    if (instance->boneSlots[0])
    {
        for (void*& slot : instance->boneSlots)
            slot = nullptr;
    }

    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        ModelInstanceAttachment& attachment = instance->attachments[i];
        DelayedRelease_Free(attachment.instance);
        delete attachment.animPlayer;
        if (EntityAnimSlots* const slots = attachment.animSlots)
        {
            slots->~EntityAnimSlots();
            Mem_Free(slots);
        }
        if (attachment.graphTexture)
            Asset_Release(attachment.graphTexture);
    }

    if (instance->attachmentHeapBlock)
        Mem_Free(instance->attachmentHeapBlock);
    FreePhysical(instance->attachmentCachedBlock);
    FreePhysical(instance->attachmentGpuBlock);
    FreeEffects(instance->effects);
    ModelMembranes_FreeBuffers(&instance->membranes);
    instance->objectState.boxes = nullptr;
    Asset_Release(instance->asset);
    FreePhysical(instance->ownGpuBlock);
    FreePhysical(instance->ownCachedBlock);
    if (instance->ownHeapBlock)
        Mem_Free(instance->ownHeapBlock);
}

// 0x822E5E08. Frees the heap block and releases the resources; each vertex buffer is locked and unlocked first.
void ModelMembranes_FreeBuffers(ModelMembranes* membranes)
{
    if (membranes->membranes)
    {
        Mem_Free(membranes->membranes);
        membranes->membranes = nullptr;
    }
    if (membranes->restBuffer)
    {
        D3DResource_Release(membranes->restBuffer);
        membranes->restBuffer = nullptr;
    }
    for (int i = 0; i < 3; ++i)
    {
        D3DVertexBuffer* buffer = membranes->simulationBuffers[i];
        if (!buffer)
            continue;
        const uint32_t base = Caff_Address(buffer->data);
        membranes->simulationPoints[i] = D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 0, 0x3000000);
        D3DResource_Unlock(membranes->simulationBuffers[i], Caff_Address(membranes->simulationBuffers[i]->data), 0);
        D3DResource_Release(membranes->simulationBuffers[i]);
        membranes->simulationBuffers[i] = nullptr;
        membranes->simulationPoints[i] = nullptr;
    }
    if (membranes->matrixBuffer)
    {
        D3DResource_Release(membranes->matrixBuffer);
        membranes->matrixBuffer = nullptr;
    }
}

// 0x82332FA8. Allocates each block that has a size and points its cursor at it.
void InstanceMemory_Allocate(ModelInstanceMemory* memory)
{
    constexpr uint32_t kProtectReadWrite = 4;
    constexpr uint32_t kProtectWriteCombine = 0x404;
    if (memory->cachedSize)
    {
        memory->cachedBlock = static_cast<uint8_t*>(XMem_AllocPhysical(memory->cachedSize, memory->cachedAlignment, kProtectReadWrite));
        memory->cachedCursor = memory->cachedBlock;
    }
    if (memory->gpuSize)
    {
        memory->gpuBlock =
            static_cast<uint8_t*>(XMem_AllocPhysical(memory->gpuSize, memory->gpuAlignment, kProtectWriteCombine));
        memory->gpuCursor = memory->gpuBlock;
    }
    if (memory->heapSize)
    {
        memory->heapBlock = static_cast<uint8_t*>(Mem_AllocAligned(memory->heapSize, 16));
        memory->heapCursor = memory->heapBlock;
        std::memset(memory->heapBlock, 0, memory->heapSize);
    }
}

// 0x82282E18. Sets every bone of a buffer nothing has written yet to the identity.
void DynamicBuffer_Reset(EntityBones* bones)
{
    if (bones->hasNoBones)
        return;
    for (uint32_t i = 0; i < bones->boneCount; ++i)
        bones->matrices[i] = g_identityMatrix;
}

// 0x822E6820. Four bone buffers from the physical block, each the bones then their vertex buffer header; the
// first is allocated alone when there's no block.
void ModelInstance_InitDynamicBuffers(void** buffers, uint32_t boneCount, ModelInstanceMemory* memory)
{
    if (!boneCount)
    {
        for (int i = 0; i < 4; ++i)
            buffers[i] = nullptr;
        return;
    }
    constexpr uint32_t kHeaderSize = 32;
    const uint32_t size = boneCount * static_cast<uint32_t>(sizeof(Matrix44)) + 16 + kHeaderSize;
    const uint32_t stride = AlignUp16(size);
    uint8_t* const block = memory->cachedCursor;
    memory->cachedUsed += 4 * stride;
    memory->cachedCursor = block + AlignUp16(4 * stride);
    buffers[0] = block;
    for (uint32_t i = 0; i < 4; ++i)
    {
        auto* bones = reinterpret_cast<EntityBones*>(reinterpret_cast<uintptr_t>(buffers[0]) + i * stride);
        if (!bones)
            bones = static_cast<EntityBones*>(XMem_AllocPhysical(size, 16, 4));
        bones->hasNoBones = 0;
        bones->boneCount = static_cast<uint16_t>(boneCount);
        auto* const header = reinterpret_cast<D3DVertexBuffer*>(&bones->matrices[bones->boneCount]);
        std::memset(header, 0, kHeaderSize);
        bones->vertexBuffer = Caff_Address(header);
        XGSetVertexBufferHeader(bones->boneCount * static_cast<uint32_t>(sizeof(Matrix44)), 4, 0, 0, header);
        XGOffsetResourceAddress(header, bones->matrices);
        DynamicBuffer_Reset(bones);
        buffers[i] = bones;
    }
}

// 0x822E83A8. The header and, per grid, 64 bytes per cell with an id, rounded up to 16.
uint32_t ModelBones_Size(const ModelBoxGrids* chunk)
{
    uint32_t size = kBoxesHeaderSize;
    const auto* const grids = reinterpret_cast<const ModelBoxGrid*>(Caff_Pointer(chunk->grids));
    for (int32_t g = 0; g < chunk->gridCount; ++g)
    {
        const ModelBoxGrid& grid = grids[g];
        const auto* const cells = reinterpret_cast<const ModelBoxCell*>(Caff_Pointer(grid.cells));
        uint32_t count = 0;
        for (int32_t i = 0; i < grid.sizeX * grid.sizeY * grid.sizeZ; ++i)
        {
            if (cells[i].cellId != -1)
                ++count;
        }
        size += AlignUp16(count * static_cast<uint32_t>(sizeof(ModelBox)));
    }
    return size;
}

// 0x822E8468. Builds a box from each cell with an id, down then deep within each column across.
void ModelBones_Init(ModelObjectState* block, ModelBoxes* boxes)
{
    block->boxes = boxes;
    boxes->boxes = reinterpret_cast<ModelBox*>(reinterpret_cast<uint8_t*>(boxes) + kBoxesHeaderSize);
    const auto* const grids = reinterpret_cast<const ModelBoxGrid*>(Caff_Pointer(block->boxGrids->grids));
    for (int32_t g = 0; g < block->boxGrids->gridCount; ++g)
    {
        const ModelBoxGrid& grid = grids[g];
        const auto* const cells = reinterpret_cast<const ModelBoxCell*>(Caff_Pointer(grid.cells));
        for (int32_t x = 0; x < grid.sizeX; ++x)
        {
            for (int32_t y = 0; y < grid.sizeY; ++y)
            {
                for (int32_t z = 0; z < grid.sizeZ; ++z)
                {
                    const ModelBoxCell& cell = cells[(grid.sizeY * z + y) * grid.sizeX + x];
                    if (cell.cellId == -1)
                        continue;
                    ModelBox& box = boxes->boxes[boxes->boxCount++];
                    box.cellId = cell.cellId;
                    box.gridCell = -1;
                    box.low = {cell.low[0], cell.low[1], cell.low[2], 0.0f};
                    box.high = {cell.high[0], cell.high[1], cell.high[2], 0.0f};
                    box.centre = {(box.low.x + box.high.x) * 0.5f, (box.low.y + box.high.y) * 0.5f,
                                 (box.low.z + box.high.z) * 0.5f, 0.0f};
                    const float dx = box.high.x - box.low.x;
                    const float dy = box.high.y - box.low.y;
                    const float dz = box.high.z - box.low.z;
                    box.radius = std::sqrt(dx * dx + dy * dy + dz * dz) * 0.5f;
                }
            }
        }
    }
}

// 0x822E6950. The heap the model's chunk 12 takes, then each attached model's own memory.
void ModelAttachments_Measure(ModelAsset* asset, ModelInstanceMemory* memory, uint8_t freeWhenUnused)
{
    const auto* const chunk = static_cast<const ModelAttachmentsChunk*>(Model_FindChunk(asset, 12));
    if (!chunk)
        return;
    const auto heap = [&](int32_t count, uint32_t size) {
        memory->heapSize += AlignUp16(static_cast<uint32_t>(count) * size);
    };
    heap(chunk->frameCount, sizeof(Matrix44));
    heap(chunk->frameCount, sizeof(Matrix44));
    heap(chunk->centreCount, sizeof(Vec4));
    heap(chunk->attachmentCount, sizeof(ModelInstanceAttachment));
    heap(chunk->steppedCount, sizeof(ModelInstanceAttachment*));
    heap(chunk->childCount, sizeof(ModelInstanceAttachment*));
    const auto* const ids = reinterpret_cast<const AssetId*>(Caff_Pointer(chunk->assetIds));
    const auto* const descs = reinterpret_cast<const ModelAttachmentDesc*>(Caff_Pointer(chunk->attachmentDescs));
    for (int32_t i = 0; i < chunk->attachmentCount; ++i)
        ModelInstance_Measure(SwappedModel(&ids[descs[i].modelIndex]), freeWhenUnused, memory);
}

// 0x822E7EA8. Makes the attached instance and points it at its frames; with an animation it gets a player and one
// slot playing it, and with a texture the instance's graph takes it.
void ModelAttachments_InitAttachment(ModelInstance* instance, ModelInstanceAttachment* attachment,
                                     const AssetId* ids, const ModelAttachmentDesc* desc,
                                     ModelInstanceMemory* memory, uint8_t freeWhenUnused, GameWorld* world)
{
    const auto id = [&](int32_t index) { return index < 0 ? nullptr : &ids[index]; };
    ModelInstance* const model = ModelInstance_Create(SwappedModel(&ids[desc->modelIndex]), freeWhenUnused, memory, world);
    attachment->instance = model;
    attachment->firstFrame = &instance->frames[desc->frameRange[0]];
    attachment->lastFrame = &instance->frames[desc->frameRange[1]];
    attachment->firstLocalFrame = &instance->localFrames[desc->frameRange[0]];
    attachment->lastLocalFrame = &instance->localFrames[desc->frameRange[1]];
    attachment->startCentre = &instance->centres[desc->centreIndex];
    attachment->firstChild = desc->childRange[0] == -1 ? nullptr : &instance->children[desc->childRange[0]];
    attachment->lastChild = desc->childRange[1] == -1 ? nullptr : &instance->children[desc->childRange[1]];

    constexpr uint32_t kHasAttachments = 0x40000000;
    constexpr uint32_t kFlagsMask = 0x30000000;
    constexpr uint32_t kCleared = 0x08000000;
    const bool hasBoxes = model->objectState.boxes && model->objectState.boxes->boxCount;
    const uint32_t flags = (desc->flags & ~2u) | (hasBoxes ? 2u : 0u);
    uint32_t bits = attachment->flags & ~(kHasAttachments | kFlagsMask | kCleared);
    if (model->attachmentCount)
        bits |= kHasAttachments;
    attachment->flags = bits | ((flags << 28) & kFlagsMask);
    attachment->childDistance = desc->childDistance;
    attachment->unk44 = 1;
    attachment->unk48 = 1;
    attachment->gridCell = -1;

    if (const AssetId* const animation = id(desc->animationIndex))
    {
        AnimMixParams params;
        params.blendType = 32;
        params.layerFade = 0.2f; // flt_82100488
        params.endMode = 64;
        params.playFade = 0.2f;
        attachment->animPlayer = AnimPlayer_Create(model);
        EntityAnimSlots* const slots = EntityAnimSlots_Create(attachment->animPlayer, 1);
        attachment->animSlots = slots;
        if (const AssetId* const events = id(desc->eventsIndex))
        {
            params.eventsId = *events;
            for (uint32_t i = 0; i < slots->slotCount; ++i)
            {
                AnimSlot* const slot = slots->slots[i];
                slot->leaveCallback = IgnoreEventLeave;
                slot->callbackContext = nullptr;
                slot->eventCallback = IgnoreEvent;
            }
        }
        AnimPlayer_PlayBorrowed(attachment->animPlayer, attachment->animSlots, 0.0f, 0x12);
        AnimRef ref;
        AnimRef_Init(&ref, animation);
        EntityAnimSlots_PlayAnimation(slots, 0, Animation_Create(&ref, 0.0f, 1.0f, 0), &params);
        if (desc->animationStart > 0.0f && desc->animationStart < 1.0f)
        {
            if (Animation* const played = slots->slots[0]->eventAnimation)
            {
                AnimClipNode_SetTime(played, desc->animationStart, false);
                AnimClip_SetPreviousTime(&played->clip, AnimPlayhead_GetTime_thisadj(&played->clip));
            }
        }
        if (desc->holdsAnimation)
            slots->slots[0]->isHeldStill = 1;
    }
    attachment->holdsAnimation = desc->holdsAnimation;

    if (const AssetId* const texture = id(desc->textureIndex))
    {
        attachment->graphTexture = Asset_Get(texture, 0);
        if (attachment->graphTexture)
        {
            D3DTexture* d3dTexture = nullptr;
            TextureResource_D3DTexture(static_cast<const TextureAsset*>(attachment->graphTexture), &d3dTexture);
            model->renderGraph->attachmentTexture = d3dTexture;
        }
    }
    attachment->name = desc->name;
}

// 0x822E6AF8. Lays out the chunk 12 frames, vectors and attachment lists in the heap, then makes each attachment;
// without memory the instance measures and owns its own.
void ModelAttachments_Init(ModelInstance* instance, ModelInstanceMemory* memory, uint8_t freeWhenUnused,
                           GameWorld* world)
{
    instance->attachments = nullptr;
    instance->attachmentCount = 0;
    instance->attachmentHeapBlock = nullptr;
    instance->attachmentCachedBlock = nullptr;
    const auto* const chunk = static_cast<const ModelAttachmentsChunk*>(Model_FindChunk(instance->asset, 12));
    if (!chunk)
        return;
    ModelInstanceMemory own = {};
    if (!memory)
    {
        ModelAttachments_Measure(instance->asset, &own, freeWhenUnused);
        InstanceMemory_Allocate(&own);
        instance->attachmentHeapBlock = own.heapCursor;
        instance->attachmentCachedBlock = own.cachedCursor;
        instance->attachmentGpuBlock = own.gpuCursor;
        memory = &own;
    }

    const auto* const frames = reinterpret_cast<const Matrix44*>(Caff_Pointer(chunk->frames));
    instance->frameCount = chunk->frameCount;
    instance->frames = TakeHeap<Matrix44>(memory, chunk->frameCount);
    instance->localFrames = TakeHeap<Matrix44>(memory, chunk->frameCount);
    for (int32_t i = 0; i < instance->frameCount; ++i)
    {
        std::memcpy(&instance->frames[i], &frames[i], sizeof(Matrix44));
        std::memcpy(&instance->localFrames[i], &frames[i], sizeof(Matrix44));
    }

    const auto* const vectors = reinterpret_cast<const float*>(Caff_Pointer(chunk->centres));
    instance->centreCount = chunk->centreCount;
    instance->centres = TakeHeap<Vec4>(memory, chunk->centreCount);
    for (int32_t i = 0; i < instance->centreCount; ++i)
        instance->centres[i] = Vec4{vectors[i * 3], vectors[i * 3 + 1], vectors[i * 3 + 2], 0.0f};

    instance->attachmentCount = chunk->attachmentCount;
    instance->attachments = TakeHeap<ModelInstanceAttachment>(memory, chunk->attachmentCount);

    const auto* const stepped = reinterpret_cast<const int32_t*>(Caff_Pointer(chunk->steppedIndices));
    instance->steppedCount = chunk->steppedCount;
    instance->steppedAttachments = TakeHeap<ModelInstanceAttachment*>(memory, chunk->steppedCount);
    for (int32_t i = 0; i < instance->steppedCount; ++i)
        instance->steppedAttachments[i] = &instance->attachments[stepped[i]];

    instance->childCount = chunk->childCount;
    if (instance->childCount)
    {
        const auto* const listed = reinterpret_cast<const int32_t*>(Caff_Pointer(chunk->childIndices));
        instance->children = TakeHeap<ModelInstanceAttachment*>(memory, chunk->childCount);
        for (int32_t i = 0; i < instance->childCount; ++i)
            instance->children[i] = &instance->attachments[listed[i]];
    }
    else
    {
        instance->children = nullptr;
    }

    const auto* const ids = reinterpret_cast<const AssetId*>(Caff_Pointer(chunk->assetIds));
    const auto* const descs = reinterpret_cast<const ModelAttachmentDesc*>(Caff_Pointer(chunk->attachmentDescs));
    for (int32_t i = 0; i < chunk->attachmentCount; ++i)
    {
        ModelAttachments_InitAttachment(instance, &instance->attachments[i], ids, &descs[i], memory, freeWhenUnused,
                                        world);
    }
}

namespace
{
// off_821071F8: the effect types by name, each type its index.
constexpr const char* kEffectTypeNames[] = {
    "null",        "heathaze", "laserbeam", "propellerblur", "propellerblurreversed", "fuel",
    "emp",         "swordtrail", "swordtrailelectric", "addwater", "removewater", "orb",
    "electricspark", "footprint", "cao", "energyshield", "smokesphere", "electricbolt",
};
constexpr uint32_t kEffectTypeCount = 18;
constexpr uint32_t kMaxModelEffects = 150;
constexpr uint32_t kAssetTypeEffectGroup = 27;
constexpr uint32_t kEmptyIdType = 0x58; // what the type of an empty id reads as
constexpr float kNoDuration = -1.0f; // flt_820FF2E8

Vec4 AsVec4(const Vec4Constant& c)
{
    return Vec4{c.x, c.y, c.z, c.w};
}

bool InFileManager(const AssetId* id)
{
    if (!*id)
        return false;
    AssetKey key(*id);
    return FileManager_Contains(&key, kAssetDatabaseAny);
}

// Copies at most 127 characters and a terminator.
void CopyEffectName(char* out, const char* name)
{
    constexpr size_t kSize = 0x80;
    size_t i = 0;
    for (; i < kSize; ++i)
    {
        out[i] = name[i];
        if (!name[i])
            return;
    }
    out[kSize - 1] = '\0';
}
} // namespace

// 0x82317CD0. Spawns the model's chunk 32 effects, up to 150, each by its type's name or else its asset; the count
// is only written once some were wanted. The Xbox's r7 is unused.
Effect** ModelInstance_CreateEffects(EffectManager* manager, const ModelEffectsChunk* chunk, uint32_t* count, void** bones,
                                     ModelInstance* instance, float time)
{
    if (!chunk->entryCount)
        return nullptr;
    const auto wanted = [](const ModelEffectDesc& entry) { return InFileManager(&entry.effectId) || entry.effectType[0]; };
    uint32_t total = 0;
    for (uint32_t i = 0; i < chunk->entryCount; ++i)
    {
        if (wanted(chunk->entries[i]))
            ++total;
    }
    total = std::min(total, kMaxModelEffects);
    if (!total)
        return nullptr;

    auto* const effects = static_cast<Effect**>(Mem_Alloc(sizeof(Effect*) * total));
    EffectSpawnBlock block;
    std::memset(&block, 0, sizeof(block));
    block.marker = kEffectSpawnMarker;
    uint32_t created = 0;
    for (const ModelEffectDesc* entry = chunk->entries; created < total; ++entry)
    {
        if (!wanted(*entry))
            continue;
        Vec4 axis{entry->axis[0], entry->axis[1], entry->axis[2], 0.0f};
        const float length = axis.x * axis.x + axis.y * axis.y + axis.z * axis.z;
        const float inverse = length == 0.0f ? 0.0f : 1.0f / std::sqrt(length);
        float s;
        float c;
        Math_SinCos(entry->angle * 0.5f, &s, &c);
        const Vec4 rotation{axis.x * inverse * s, axis.y * inverse * s, axis.z * inverse * s, c};
        const Vec4 position{entry->position[0], entry->position[1], entry->position[2], 0.0f};
        block.position = position;
        block.axis = Quat_Rotate(rotation, AsVec4(kVecUnitZ));
        block.xAxis = Quat_Rotate(rotation, AsVec4(kVecUnitX));
        block.yAxis = Quat_Rotate(rotation, AsVec4(kVecUnitY));
        block.extents = Vec4{entry->extents[0], entry->extents[1], entry->extents[2], 0.0f};
        block.placedPosition = block.position;
        block.placedAxis = block.axis;
        block.placedXAxis = block.xAxis;
        block.placedYAxis = block.yAxis;
        block.placementFlags[0] = 0;
        block.placementFlags[2] = 0;
        block.placementFlags[3] = 0;
        block.followedFrame = 0;
        block.boltIndex = entry->boltIndex;
        block.boltColour = entry->boltColour;
        block.ringCount = entry->hasFuelShape ? entry->fuelRingCount : 1;
        block.bulge = entry->hasFuelShape ? entry->fuelBulge : 0.0f;
        block.boneIndex = entry->bone;
        block.boneBuffers = bones;

        Effect* effect = nullptr;
        if (!entry->effectType[0])
        {
            const AssetId id = entry->effectId;
            const uint32_t type = id ? id >> 24 : kEmptyIdType;
            if (type == kAssetTypeEffectGroup)
            {
                effect = EffectManager_CreateGroup(manager, &id, &block, true, false, 0, time, kNoDuration, 0, 0);
            }
            else
            {
                const auto* const asset = static_cast<const uint32_t*>(Asset_Get(&id, 0));
                effect = EffectManager_CreateEffect(manager, const_cast<uint32_t*>(asset), 0, &block, true, false, 0,
                                                    time, 0, 0, kNoDuration, 0, 0);
                auto* const system = static_cast<ParticleSystem*>(manager->systems[0]);
                if (manager->blocksSpawning && !asset[0] && system)
                {
                    for (ParticleSystem::BufferNode* node = system->firstBuffer; node; node = node->next)
                    {
                        GpuParticleBuffer* const item = node->buffer;
                        if (item->isStopped)
                            continue;
                        item->isStopped = 1;
                        if (item->vertexBuffer)
                        {
                            D3DResource_Release(item->vertexBuffer);
                            item->vertexBuffer = nullptr;
                        }
                        item->vertices = nullptr;
                        if (item->queuedRecords)
                        {
                            Mem_Free(item->queuedRecords);
                            item->queuedRecords = nullptr;
                        }
                        item->queuedCount = 0;
                        item->queuedEmitterCount = 0;
                    }
                }
            }
        }
        else
        {
            uint32_t type = kEffectTypeCount;
            for (uint32_t i = 0; i < kEffectTypeCount; ++i)
            {
                if (!String_CompareCaseless(kEffectTypeNames[i], entry->effectType))
                {
                    type = i;
                    break;
                }
            }
            if (type != kEffectTypeCount)
            {
                void* const asset = InFileManager(&entry->effectId) ? Asset_Get(&entry->effectId, 0) : nullptr;
                effect = EffectManager_CreateEffectOfType(manager, type, asset, &block, true, false, 0, time, instance,
                                                          entry);
            }
        }
        // The Xbox keeps a failed effect's slot for the next.
        effects[created] = effect;
        if (!effect)
        {
            --total;
            continue;
        }

        int32_t bar = 0x7F;
        while (bar >= 0 && entry->name[bar] != '|')
            --bar;
        if (bar == 0x7F)
        {
            effect->name[0] = '\0';
        }
        else
        {
            const char* const start = entry->name + bar + 1;
            if (const char* const marked = std::strstr(start, "EFFECT_"))
            {
                // The Xbox bounds the name by the end of the name field.
                if (marked + 7 >= entry->name + sizeof(entry->name) - 1)
                    effect->name[0] = '\0';
                else
                    CopyEffectName(effect->name, marked + 7);
            }
            else
            {
                CopyEffectName(effect->name, start);
            }
        }
        ++created;
        effect->isActive = entry->startsShown;
    }
    *count = total;
    return effects;
}

namespace
{
constexpr int kModelEffectSlot = 12;   // chunk 32
constexpr int kModelMembraneSlot = 18; // chunk 35
constexpr uint32_t kLockFlags = 0x3000000;

// kMembraneIdentityRows: the first three rows of the identity.
constexpr float kMembraneIdentityRows[12] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};

// A model's chunk 35: per membrane, its first vertex, columns and rows, its points, then a byte per point.
struct ModelMembranesChunk
{
    uint32_t membraneCount; // 0x00, the membrane count
    uint32_t vertexCount;   // 0x04, the vertex count
};
struct ModelMembraneDesc
{
    uint32_t firstVertex; // 0x00, the first vertex
    uint32_t columns;     // 0x04, the columns
    uint32_t rows;        // 0x08, the rows
};

void* LockBuffer(D3DVertexBuffer* buffer)
{
    const uint32_t base = Caff_Address(buffer->data);
    return D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 0, kLockFlags);
}

void UnlockBuffer(D3DVertexBuffer* buffer)
{
    D3DResource_Unlock(buffer, Caff_Address(buffer->data), 0);
}

float Length3(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

// All four lanes over the length of the first three; a zero vector stays zero.
Vec4 Normalize4(const Vec4& v)
{
    const float length = v.x * v.x + v.y * v.y + v.z * v.z;
    if (length == 0.0f)
        return Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const float inverse = 1.0f / std::sqrt(length);
    return Vec4{v.x * inverse, v.y * inverse, v.z * inverse, v.w * inverse};
}

Vec4 Cross(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}
} // namespace

// 0x822E56C0. Makes the membranes' vertex buffers from the model's chunk 35: the points with w set for the pinned
// ones, and per membrane its spring lengths and a frame from its first corner.
void ModelMembranes_CreateBuffers(ModelMembranes* membranes, const ModelInstance* instance)
{
    if (!instance->asset->parts)
        return;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(instance->asset->parts));
    const auto* const chunk = static_cast<const ModelMembranesChunk*>(chunks->chunks[kModelMembraneSlot]);
    if (!chunk)
        return;
    constexpr float kOne = 1.0f;         // flt_82000C1C
    constexpr float kStretch = 1.2f;     // flt_8210389C
    constexpr float kSpringStrength = 240.0f;     // flt_8210A1D0
    constexpr float kDamping = 0.999f;   // flt_82109ACC
    constexpr float kDampingStep = 0.0005f; // flt_8210A1D4
    constexpr float kMinDamping = 0.15f; // flt_821003D8
    constexpr float kMaxPullPerColumn = 1000.0f;    // flt_8210038C
    membranes->vertexCount = chunk->vertexCount;
    membranes->membraneCount = chunk->membraneCount;

    membranes->matrixBuffer = D3DDevice_CreateVertexBuffer(membranes->vertexCount * 64, 0, 0);
    membranes->matrices = LockBuffer(membranes->matrixBuffer);
    for (uint32_t i = 0; i < membranes->vertexCount; ++i)
        std::memcpy(static_cast<uint8_t*>(membranes->matrices) + i * 64, kMembraneIdentityRows, sizeof(kMembraneIdentityRows));
    UnlockBuffer(membranes->matrixBuffer);

    const uint32_t bytes = membranes->vertexCount * static_cast<uint32_t>(sizeof(Vec4));
    membranes->restBuffer = D3DDevice_CreateVertexBuffer(bytes, 0, 0);
    for (D3DVertexBuffer*& buffer : membranes->simulationBuffers)
        buffer = D3DDevice_CreateVertexBuffer(bytes, 0, 0);
    membranes->simulationPoints[2] = LockBuffer(membranes->simulationBuffers[2]);
    std::memset(membranes->simulationPoints[2], 0, bytes);
    UnlockBuffer(membranes->simulationBuffers[2]);
    membranes->writtenBuffer = 1;
    membranes->membranes = static_cast<ModelMembrane*>(Mem_Alloc(sizeof(ModelMembrane) * chunk->membraneCount));

    auto* const points = static_cast<Vec4*>(LockBuffer(membranes->restBuffer));
    membranes->simulationPoints[0] = LockBuffer(membranes->simulationBuffers[0]);
    auto* const simulated = static_cast<Vec4*>(membranes->simulationPoints[0]);
    membranes->simulationPoints[1] = LockBuffer(membranes->simulationBuffers[1]);
    UnlockBuffer(membranes->simulationBuffers[1]);

    const auto* desc = reinterpret_cast<const ModelMembraneDesc*>(chunk + 1);
    for (uint32_t m = 0; m < chunk->membraneCount; ++m)
    {
        ModelMembrane& membrane = membranes->membranes[m];
        membrane.firstVertex = desc->firstVertex;
        membrane.columns = desc->columns;
        membrane.rows = desc->rows;
        const uint32_t count = desc->rows * desc->columns;
        const auto* const positions = reinterpret_cast<const float*>(desc + 1);
        const auto* const pinned = reinterpret_cast<const uint8_t*>(positions + count * 3);
        for (uint32_t i = 0; i < count; ++i)
            points[desc->firstVertex + i] = Vec4{positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2], 0.0f};
        std::memcpy(&simulated[desc->firstVertex], &points[desc->firstVertex], count * sizeof(Vec4));
        for (uint32_t i = 0; i < count; ++i)
            simulated[desc->firstVertex + i].w = pinned[i] ? kOne : 0.0f;

        if (count > 1)
        {
            const Vec4& p0 = simulated[desc->firstVertex];
            const Vec4& p1 = simulated[desc->firstVertex + 1];
            const Vec4& below = simulated[desc->firstVertex + desc->columns];
            const Vec4 across{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z, p1.w - p0.w};
            const Vec4 down{p0.x - below.x, p0.y - below.y, p0.z - below.z, p0.w - below.w};
            membrane.restAcross = Length3(Vec4{p0.x - p1.x, p0.y - p1.y, p0.z - p1.z, 0.0f});
            membrane.restDown = Length3(down);
            membrane.stretchedAcross = membrane.restAcross * kStretch;
            membrane.stretchedDown = membrane.restDown * kStretch;
            membrane.springStrength = kSpringStrength;
            membrane.damping = kDamping - static_cast<float>(desc->columns - 1) * kDampingStep;
            if (membrane.damping < kMinDamping)
                membrane.damping = kMinDamping;
            membrane.maxPull = static_cast<float>(desc->columns) * kMaxPullPerColumn;
            membrane.shortestRest = membrane.restAcross >= membrane.restDown ? membrane.restDown : membrane.restAcross;
            const Vec4 normal = Cross(down, across);
            membrane.axes[0] = Normalize4(across);
            membrane.axes[1] = Normalize4(normal);
            membrane.axes[2] = Normalize4(Cross(across, normal));
        }
        else
        {
            membrane.restAcross = 0.0f;
            membrane.restDown = 0.0f;
            membrane.stretchedAcross = 0.0f;
            membrane.stretchedDown = 0.0f;
            membrane.springStrength = kSpringStrength;
            membrane.damping = kDamping;
            membrane.maxPull = kMaxPullPerColumn;
            membrane.shortestRest = 0.0f;
            membrane.axes[0] = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
            membrane.axes[1] = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
            membrane.axes[2] = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
        }
        desc = reinterpret_cast<const ModelMembraneDesc*>(pinned + count);
    }
    UnlockBuffer(membranes->simulationBuffers[0]);
    UnlockBuffer(membranes->restBuffer);
    membranes->hasStepped = 0;
}

// 0x822E20B0. What an instance of the model takes: itself, its graph instance, effects state, data and sections,
// its attachments' own, the bone buffers and the boxes. The bone buffers' alignment of 16 never raises cachedAlignment.
void ModelInstance_Measure(const AssetId* id, uint8_t freeWhenUnused, ModelInstanceMemory* memory)
{
    auto* const asset = static_cast<ModelAsset*>(Asset_Get(id, freeWhenUnused));
    memory->heapSize += AlignUp16(static_cast<uint32_t>(sizeof(ModelInstance)));
    memory->heapSize += AlignUp16(static_cast<uint32_t>(sizeof(RenderGraphInstance)));
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(asset->parts));
    const auto* const slot = static_cast<const uint32_t*>(chunks->chunks[kModelRenderGraphSlot]);
    const auto* const graph = reinterpret_cast<const RenderGraph*>(Caff_Pointer(slot[0]));
    if (graph->effects)
    {
        const auto* const effects = reinterpret_cast<const RenderGraphEffectsAsset*>(Caff_Pointer(graph->effects));
        memory->heapSize += AlignUp16(RenderGraphEffects_StateSize(effects));
    }
    RenderGraphInstance_Measure(graph, memory);
    ModelAttachments_Measure(asset, memory, freeWhenUnused);

    const uint32_t bones =
        RenderGraph_HasSkeleton(graph) ? static_cast<uint32_t>(RenderGraph_GetBoneCount(graph)) : 0;
    if (bones)
    {
        const uint32_t stride = AlignUp16(bones * static_cast<uint32_t>(sizeof(Matrix44)) + 48);
        memory->cachedSize += AlignUp16(4 * stride);
    }
    if (const auto* const boxes = static_cast<const ModelBoxGrids*>(Model_FindChunk(asset, 0)))
        memory->heapSize += ModelBones_Size(boxes);
    Asset_Release(asset);
}

// 0x82BC3F38
uint32_t RenderGraph_GetLodDistances(const RenderGraph* graph, float* out, uint32_t max)
{
    if (!graph->lodListCount)
        return 0;
    const auto* const list = reinterpret_cast<const ModelLodList*>(Caff_Pointer(graph->lodLists));
    const auto* const levels = reinterpret_cast<const ModelLodLevel*>(Caff_Pointer(list->levels));
    uint32_t count = 0;
    for (; count < list->levelCount && count < max; ++count)
        out[count] = levels[count].startDistance;
    return count;
}

// 0x822E2F90. Builds the instance in the memory: its graph instance, bone buffers, attachments, boxes, effects and
// membranes; the first two tints are blue and gold, the third grey.
ModelInstance* ModelInstance_Construct(void* modelAsset, const AssetId* id, ModelInstanceMemory* memory,
                                       int32_t ownsMemory, uint8_t freeWhenUnused, GameWorld* world)
{
    constexpr uint32_t kUnsetEffects = 0xB00BB00B;
    // unk_82107810: the three tint slots' colours.
    constexpr float kTints[3][3] = {{0.443f, 0.541f, 0.808f}, {0.71f, 0.643f, 0.416f}, {0.659f, 0.659f, 0.659f}};
    auto* const asset = static_cast<ModelAsset*>(modelAsset);
    ModelInstance* const instance = TakeHeap<ModelInstance>(memory, 1);
    if (ownsMemory)
    {
        instance->ownHeapBlock = instance;
        instance->ownCachedBlock = memory->cachedCursor;
        instance->ownGpuBlock = memory->gpuCursor;
    }
    instance->asset = asset;
    instance->assetId = *id;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(asset->parts));
    instance->renderGraph = RenderGraphInstance_Create(static_cast<const uint32_t*>(chunks->chunks[kModelRenderGraphSlot]),
                                                 memory, chunks->chunks[23], chunks->chunks[22]);
    if (g_modelsWithoutMips.contains(asset))
        ModelInstance_ReacquireStreamedTextures(instance);

    const auto* const slot = static_cast<const uint32_t*>(chunks->chunks[kModelRenderGraphSlot]);
    const auto* const graph = reinterpret_cast<const RenderGraph*>(Caff_Pointer(slot[0]));
    const uint32_t bones =
        RenderGraph_HasSkeleton(graph) ? static_cast<uint32_t>(RenderGraph_GetBoneCount(graph)) : 0;
    ModelInstance_InitDynamicBuffers(instance->boneSlots, bones, memory);
    ModelAttachments_Init(instance, memory, freeWhenUnused, world);
    ModelAttachments_Reset(instance, &g_identityMatrix, false, 0);
    ModelAttachments_TransformCentres(instance, &g_identityMatrix);
    ModelAttachments_ComputeBounds(instance);

    const auto* const boxChunk = static_cast<const ModelBoxGrids*>(Model_FindChunk(asset, 0));
    instance->objectState.boxGrids = boxChunk;
    instance->objectState.renderGraph = instance->renderGraph;
    instance->objectState.objectValues = reinterpret_cast<ModelObjectValueSlots*>(&instance->objectValues);
    instance->objectState.boxes = nullptr;
    if (boxChunk)
    {
        auto* const boxes = reinterpret_cast<ModelBoxes*>(memory->heapCursor);
        const uint32_t size = ModelBones_Size(boxChunk);
        memory->heapCursor += size;
        memory->heapUsed += size;
        ModelBones_Init(&instance->objectState, boxes);
    }

    ModelInstanceEffects& effects = instance->effects;
    effects.effectCount = 0;
    effects.effects = nullptr;
    effects.unk04 = kUnsetEffects;
    effects.unk14 = kUnsetEffects;
    effects.unk00 = kUnsetEffects;
    effects.unk0C = kUnsetEffects;
    if (const auto* const effectChunk = static_cast<const ModelEffectsChunk*>(chunks->chunks[kModelEffectSlot]))
    {
        if (!world)
            world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
        if (world && world->effectManager)
        {
            effects.effects = ModelInstance_CreateEffects(world->effectManager, effectChunk, &effects.effectCount, instance->boneSlots,
                                                        instance, world->clock.time);
        }
    }
    ModelMembranes_CreateBuffers(&instance->membranes, instance);

    std::memset(instance->sphereMasks, 0xFF, sizeof(instance->sphereMasks));
    std::memset(instance->unk104, 0xFF, sizeof(instance->unk104));
    std::memset(instance->unk108, 0xFF, sizeof(instance->unk108));
    instance->objectValues.firstSlotChanged = 1;
    instance->objectValues.secondSlotChanged = 1;
    for (int32_t i = 0; i < 3; ++i)
        RenderGraphInstance_SetTint(instance->renderGraph, i, kTints[i][0], kTints[i][1], kTints[i][2]);
    instance->lightHandles = nullptr;
    instance->lightCount = 0;
    instance->tintPulses = 0;
    instance->needsUpdate = instance->renderGraph->effects || effects.effectCount || instance->membranes.membraneCount || instance->attachmentCount;
    return instance;
}

// 0x822E2240. Without memory given, the instance's memory is measured and allocated here, and the instance owns it.
ModelInstance* ModelInstance_Create(const AssetId* id, uint8_t freeWhenUnused, ModelInstanceMemory* memory,
                                    GameWorld* world)
{
    ModelInstanceMemory measured = {};
    int32_t ownsMemory = 0;
    void* asset = Asset_Get(id, freeWhenUnused);
    if (!memory)
    {
        ModelInstance_Measure(id, freeWhenUnused, &measured);
        InstanceMemory_Allocate(&measured);
        memory = &measured;
        ownsMemory = 1;
    }
    return ModelInstance_Construct(asset, id, memory, ownsMemory, freeWhenUnused, world);
}

// 0x822E22F0. An instance of an asset the caller has, measured by the asset with the id; it owns its memory.
ModelInstance* ModelInstance_CreateFromAsset(void* asset, const AssetId* id)
{
    Asset_Get(id, 0);
    ModelInstanceMemory measured = {};
    ModelInstance_Measure(id, 0, &measured);
    InstanceMemory_Allocate(&measured);
    return ModelInstance_Construct(asset, id, &measured, 1, 0, nullptr);
}

// 0x822E2EF8. A player from the anim allocator for the instance's render graph, its data and its effects.
AnimPlayer* AnimPlayer_Create(ModelInstance* instance)
{
    const auto* const graph = reinterpret_cast<const RenderGraphInstance*>(instance->renderGraph);
    const uint32_t type = 0;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    void* block = Allocator_OrDefault(g_animAllocator)->AllocObject(sizeof(AnimPlayer), info);
    if (!block)
        return nullptr;
    return new (block) AnimPlayer(graph->graph, graph->graphData, graph->effects);
}

// 0x822DADE0. Drops the top's levels and queues the top for release four flushes on, unless it's queued or
// loading; the loading screen is kept alive either way.
void StreamedTexture_QueueTopRelease(StreamedTexture* texture)
{
    if (texture->topAsset && !(texture->flags & kStreamedTextureTopQueued) &&
        !(texture->flags & kStreamedTextureTopLoading))
    {
        texture->flags |= kStreamedTextureTopQueued;
        auto* request = reinterpret_cast<StreamedTextureRequest*>(RingQueue_PushBack(g_textureReleaseQueue));
        texture->topRecord->levelCount = 0;
        request->texture = texture;
        request->releaseFlush = static_cast<uint8_t>(g_textureFlushCount + 4);
    }
    LoadingScreen_KeepAlive();
}

// 0x822D9798. Releases the top levels of each of the model's textures and keeps them from loading again.
void ModelAsset_DisableTopMips(ModelAsset* model)
{
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    auto* chunks = reinterpret_cast<ModelChunks*>(Caff_Pointer(model->parts));
    const auto* graph = static_cast<const uint32_t*>(chunks->chunks[kModelRenderGraphSlot]);
    const auto* header = reinterpret_cast<const RenderGraph*>(Caff_Pointer(*graph));
    auto* textures = static_cast<ModelTextureBinding*>(chunks->renderGraph);
    for (int32_t i = 0; i < header->textureCount; ++i)
    {
        StreamedTexture* texture = textures[i].streamedTexture;
        if (!texture)
            continue;
        if (!(texture->flags & kStreamedTextureNoTop))
            StreamedTexture_QueueTopRelease(texture);
        texture->flags |= kStreamedTextureNoTop;
    }
}

std::set<ModelAsset*> g_modelsWithoutMips; // 0x82E1B900

// 0x822E35B0. Adds the instance's model, then its attachments' models depth first, to models.
void ModelInstance_CollectModels(const ModelInstance* instance, std::set<ModelAsset*>* models)
{
    std::deque<const ModelInstance*> stack;
    stack.push_back(instance);
    while (!stack.empty())
    {
        const ModelInstance* const current = stack.back();
        stack.pop_back();
        models->insert(current->asset);
        for (int32_t i = 0; i < current->attachmentCount; ++i)
        {
            if (current->attachments[i].instance)
                stack.push_back(current->attachments[i].instance);
        }
    }
}

// 0x822E36B8. Drops the mip assets of the streamed textures of every model the instance reaches, once per model
// until it's reacquired; the Xbox checks and inserts each model twice.
void ModelInstance_ReleaseStreamedTextures(const ModelInstance* instance)
{
    std::set<ModelAsset*> models;
    ModelInstance_CollectModels(instance, &models);
    for (ModelAsset* const model : models)
    {
        if (g_modelsWithoutMips.count(model))
            continue;
        auto* const chunks = reinterpret_cast<ModelChunks*>(Caff_Pointer(model->parts));
        const auto* const graph = static_cast<const uint32_t*>(chunks->chunks[kModelRenderGraphSlot]);
        const auto* const header = reinterpret_cast<const RenderGraph*>(Caff_Pointer(*graph));
        auto* const textures = static_cast<ModelTextureBinding*>(chunks->renderGraph);
        for (uint32_t i = 0; i < static_cast<uint32_t>(header->textureCount); ++i)
        {
            StreamedTexture* const texture = textures[i].streamedTexture;
            if (!texture)
                continue;
            ScopedRecursiveLock paint(&g_texturePaintLock);
            ScopedRecursiveLock lock(&g_streamedTextureLock);
            if (texture->mipAsset && !Asset_Release(texture->mipAsset))
            {
                texture->mipAsset = nullptr;
                texture->flags |= kStreamedTextureMipsStale;
            }
        }
        g_modelsWithoutMips.insert(model);
    }
}

// 0x822E38F0. Gets the mip assets back for every released model the instance reaches.
void ModelInstance_ReacquireStreamedTextures(const ModelInstance* instance)
{
    std::set<ModelAsset*> models;
    ModelInstance_CollectModels(instance, &models);
    for (ModelAsset* const model : models)
    {
        if (g_modelsWithoutMips.find(model) == g_modelsWithoutMips.end())
            continue;
        ModelAsset_RestoreMips(model);
        g_modelsWithoutMips.erase(model);
    }
}

// 0x82211F58
void Skeleton_GetBone(Skeleton* skeleton, int32_t index, SkeletonBone** out)
{
    *out = reinterpret_cast<SkeletonBone*>(Caff_Pointer(skeleton->bones)) + index;
}

// 0x82211FD8
uint16_t Skeleton_GetBoneCount(const Skeleton* skeleton)
{
    return skeleton->boneCount;
}

// 0x82211F70. The graph's skeleton's bones; null without a skeleton or bones.
void ModelInstance_GetBoneArray(const RenderGraph* graph, SkeletonBone** out)
{
    auto* const skeleton = reinterpret_cast<Skeleton*>(Caff_Pointer(graph->skeleton));
    if (skeleton && Skeleton_GetBoneCount(skeleton) > 0)
        Skeleton_GetBone(skeleton, 0, out);
    else
        *out = nullptr;
}

// 0x82211FE0
bool RenderGraph_HasSkeleton(const RenderGraph* graph)
{
    const auto* const skeleton = reinterpret_cast<const Skeleton*>(Caff_Pointer(graph->skeleton));
    return skeleton && Skeleton_GetBoneCount(skeleton) > 0;
}

// 0x822129C0. The first effect named so, case ignored, or null.
Effect* LocatorList_FindByName(const ModelInstanceEffects* effects, const char* name)
{
    for (uint32_t i = 0; i < effects->effectCount; ++i)
    {
        Effect* const effect = effects->effects[i];
        if (effect && !String_CompareCaseless(effect->name, name, sizeof(effect->name)))
            return effect;
    }
    return nullptr;
}

// 0x82235610. The instance of the first effect named so, case ignored, or null.
EffectInstance* LocatorList_FindInstanceByName(const ModelInstanceEffects* effects, const char* name)
{
    for (uint32_t i = 0; i < effects->effectCount; ++i)
    {
        Effect* const effect = effects->effects[i];
        if (effect && !String_CompareCaseless(effect->name, name, sizeof(effect->name)))
            return effect->instance;
    }
    return nullptr;
}

// 0x82227640. The next effect named so after the one whose id matches after's, or null.
Effect* LocatorList_FindNextByName(const ModelInstanceEffects* effects, const char* name, const Effect* after)
{
    bool found = false;
    for (uint32_t i = 0; i < effects->effectCount; ++i)
    {
        Effect* const effect = effects->effects[i];
        if (!effect)
            continue;
        if (!found)
        {
            if (effect->id == after->id)
                found = true;
        }
        else if (!String_CompareCaseless(effect->name, name, sizeof(effect->name)))
        {
            return effect;
        }
    }
    return nullptr;
}

// 0x822E2630. White clears the tint; otherwise it's set as given, or pulsed towards white by pulsePosition while
// pulseStrength and isPulsing are set.
void ModelInstance_SetTintColor(ModelInstance* instance, const float* color)
{
    auto* const block = reinterpret_cast<RenderGraphInstance*>(instance->renderGraph);
    if (color[0] == 1.0f && color[1] == 1.0f && color[2] == 1.0f && color[3] == 1.0f)
    {
        block->flags &= ~0x20000000u;
        return;
    }
    float alpha;
    if (instance->pulseStrength == 0.0f || !instance->isPulsing)
    {
        block->tint[0] = color[0];
        block->tint[1] = color[1];
        block->tint[2] = color[2];
        alpha = color[3];
    }
    else
    {
        const float pulse = (1.0f - Math_PolynomialCos(instance->pulsePosition * 6.2831855f)) * 0.475f + 0.05f;
        block->tint[0] = (color[0] - 1.0f) * pulse + 1.0f;
        block->tint[1] = (color[1] - 1.0f) * pulse + 1.0f;
        block->tint[2] = (color[2] - 1.0f) * pulse + 1.0f;
        alpha = (color[3] - 1.0f) * pulse + 1.0f;
    }
    uint32_t flags = block->flags | 0x20000000u;
    block->flags = flags;
    block->tint[3] = alpha;
    flags = (flags & ~0x10000000u) | (alpha != 1.0f ? 0x10000000u : 0u);
    block->flags = flags;
}

namespace
{
// Frees the instance's environment entries and its handle array.
void FreeEnvironmentHandles(ModelInstance* instance, GameWorld* world)
{
    if (instance->lightCount)
    {
        for (int32_t i = 0; i < instance->lightCount; ++i)
            FxGravityGun_RemoveEntry(world->environment, instance->lightHandles[i]);
        instance->lightCount = 0;
    }
    if (instance->lightHandles)
    {
        Mem_Free(instance->lightHandles);
        instance->lightHandles = nullptr;
    }
}
} // namespace

// 0x822E2780. Frees the instance's world environment entries, then those of its attachments' instances, skipping
// attachments with firstChild set; one level deep.
void ModelInstance_RemoveLights(ModelInstance* instance, GameWorld* world)
{
    FreeEnvironmentHandles(instance, world);
    const int32_t count = instance->attachmentCount;
    for (int32_t i = 0; i < count; ++i)
    {
        if (!instance->attachments[i].firstChild)
            FreeEnvironmentHandles(instance->attachments[i].instance, world);
    }
}

namespace
{
constexpr uint32_t kMaxMembranes = 9;
constexpr uint32_t kPointList = 1; // D3DPT_POINTLIST

// word_82D9BB6C, and word_82D9BC10 is the same: FLOAT4 POSITION0 from stream 0 and POSITION1 from stream 1.
constexpr D3DVertexElement kMembraneElements[] = {
    {0, 0, 0x1A23A6, 0, 0, 0, 0},
    {1, 0, 0x1A23A6, 0, 0, 1, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}, // D3DDECL_END
};

// A draw from g_randomSeed in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

// SetVertexShaderConstantF's pending mask: a bit per group of four registers, from bit 63 down.
uint64_t ConstantMask(uint32_t start, uint32_t count)
{
    const uint32_t first = start / 4;
    const uint32_t last = (start + count - 1) / 4;
    return static_cast<uint64_t>(static_cast<int64_t>(1ull << 63) >> (last - first)) >> first;
}

// Points a memory export stream at the data: its GPU address, the format, then the element count.
void SetExportStream(uint32_t* constants, const void* data, uint32_t count)
{
    constants[0] = (D3D_GpuAddress(data) >> 2) | 0x40000000;
    constants[1] = 0x4B000000;
    constants[2] = 0x4B072602; // the Xbox also keeps bits 0xC0F8 of an uninitialised stack word
    constants[3] = 0x4B000000 | count;
}

Vec4 ScaleVec(const Vec4& v, float scale)
{
    return {v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

// The direction through the matrix's rows 0 to 2; with point set, row 3 is added.
Vec4 TransformByRows(const Matrix44& m, const Vec4& v, bool point)
{
    Vec4 out{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x, v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y,
             v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z, v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w};
    if (point)
        out = {out.x + m.r[3].x, out.y + m.r[3].y, out.z + m.r[3].z, out.w + m.r[3].w};
    return out;
}
} // namespace

// 0x822E2B80. The next chunk 32 entry after after named name: its position, and its z axis turned by its rotation,
// carried through its bone in the world's bone slot and then transform.
const ModelEffectDesc* ModelInstance_FindNamedPoint(const ModelInstance* instance, const GameWorld* world,
                                                      const char* name, const Matrix44* transform, Vec4* position,
                                                      Vec4* direction, const ModelEffectDesc* after)
{
    constexpr int32_t kNoBone = -1;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(instance->asset->parts));
    const auto* const chunk = static_cast<const ModelEffectsChunk*>(chunks->chunks[kModelEffectSlot]);
    if (!chunk)
        return nullptr;
    const ModelEffectDesc* const end = chunk->entries + chunk->entryCount;
    const ModelEffectDesc* entry = after ? after + 1 : chunk->entries;
    while (entry < end && std::strncmp(name, entry->name, sizeof(entry->name)))
        ++entry;
    if (entry >= end)
        return nullptr;
    *position = Vec4{entry->position[0], entry->position[1], entry->position[2], 0.0f};
    const Vec4 axis{entry->axis[0], entry->axis[1], entry->axis[2], 0.0f};
    const float length = axis.x * axis.x + axis.y * axis.y + axis.z * axis.z;
    const float inverse = length == 0.0f ? 0.0f : 1.0f / std::sqrt(length);
    float s = 0.0f;
    float c = 0.0f;
    Math_SinCos(entry->angle * 0.5f, &s, &c);
    if (direction)
    {
        const Vec4 rotation{axis.x * inverse * s, axis.y * inverse * s, axis.z * inverse * s, c};
        *direction = Quat_Rotate(rotation, AsVec4(kVecUnitZ));
    }
    if (static_cast<int32_t>(entry->bone) != kNoBone)
    {
        const uint32_t slot = world ? world->frameIndex : 0;
        Matrix44 bone;
        EntityBones_GetMatrix(&bone, static_cast<const EntityBones*>(instance->boneSlots[slot]),
                                    static_cast<int32_t>(entry->bone));
        *position = TransformByRows(bone, *position, true);
        if (direction)
            *direction = TransformByRows(bone, *direction, false);
    }
    if (transform)
    {
        *position = TransformByRows(*transform, *position, true);
        if (direction)
            *direction = TransformByRows(*transform, *direction, false);
    }
    return entry;
}

// 0x822E5F88. Makes the membrane shaders, binds their declaration and takes the noise texture, once.
void ModelMembranes_InitResources()
{
    if (g_membraneSimulationVertexShader)
        return;
    AssetId id;
    NamedAssets_Find("drawModelMembranesSimulationVertexShader", &id);
    void* asset = Asset_Get(&id, 0);
    g_membraneSimulationVertexShader = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    NamedAssets_Find("drawModelMembranesMatrixReconstructionVertexShader", &id);
    asset = Asset_Get(&id, 0);
    g_membraneMatrixVertexShader = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    NamedAssets_Find("drawModelMembranesMemExportDummyPixelShader", &id);
    asset = Asset_Get(&id, 0);
    g_membraneDummyPixelShader = D3DDevice_CreatePixelShader(asset);
    Asset_Release(asset);

    const uint32_t strides[2] = {16, 16};
    D3DVertexDeclaration* declaration = D3DDevice_CreateVertexDeclaration(kMembraneElements);
    D3DVertexShader_Bind(g_membraneSimulationVertexShader, declaration, strides);
    D3DResource_Release(declaration);
    declaration = D3DDevice_CreateVertexDeclaration(kMembraneElements);
    D3DVertexShader_Bind(g_membraneMatrixVertexShader, declaration, strides);
    D3DResource_Release(declaration);

    NamedAssets_Find("fx2DNoiseTexture", &id);
    g_membraneNoiseAsset = static_cast<TextureAsset*>(Asset_Get(&id, 0));
    TextureResource_D3DTexture(g_membraneNoiseAsset, &g_membraneNoiseTexture);
}

// 0x822E60E0. Frees what ModelMembranes_InitResources made, unbinding each; sampler 0 is cleared when the noise
// texture is bound anywhere.
void ModelMembranes_ReleaseResources()
{
    if (g_membraneSimulationVertexShader)
        Resource_UnbindVertexShaderAndRelease(&g_membraneSimulationVertexShader);
    if (g_membraneMatrixVertexShader)
        Resource_UnbindVertexShaderAndRelease(&g_membraneMatrixVertexShader);
    if (g_membraneDummyPixelShader)
        Resource_UnbindPixelShaderAndRelease(&g_membraneDummyPixelShader);
    if (!g_membraneNoiseAsset)
        return;
    if (g_membraneNoiseTexture && D3DResource_IsSet(g_membraneNoiseTexture, g_device))
        D3DDevice_SetTexture(g_device, 0, nullptr, 0x80000000);
    Asset_Release(g_membraneNoiseAsset);
    g_membraneNoiseAsset = nullptr;
    g_membraneNoiseTexture = nullptr;
}

// 0x822E6290. One step on the GPU: the points in simulationBuffers[from] and simulationBuffers[2] are moved by the
// force, the noise texture and the wind sources, exported to simulationBuffers[to] and back to simulationBuffers[2].
void ModelMembranes_Simulate(ModelMembranes* membranes, const Vec4* winds, uint32_t from, uint32_t to, Vec4 force)
{
    constexpr float kStep = 1.0f / 60.0f;   // flt_82109914
    constexpr float kRandomScale = 69621.0f; // flt_8210A254
    D3DDevice* const device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_membraneSimulationVertexShader);
    D3DDevice_SetPixelShader(device, g_membraneDummyPixelShader);
    D3DDevice_SetStreamSource(device, 0, membranes->simulationBuffers[from], 0, 0, 1);
    D3DDevice_SetStreamSource(device, 1, membranes->simulationBuffers[2], 0, 0, 1);
    SetExportStream(&device->vertexConstants203To204[0], membranes->simulationPoints[to], membranes->vertexCount & 0x7FFFFF);
    device->dirtyVertexConstants |= 0x2000;
    SetExportStream(&device->vertexConstants203To204[4], membranes->simulationPoints[2], membranes->vertexCount & 0x7FFFFF);
    device->dirtyVertexConstants |= 0x1000;

    // c205 and c206: the force, the step, a random offset, 10 and -5; c206's w is uninitialised on the Xbox.
    float constants[2 * (kMaxMembranes + 1) * 4] = {};
    constants[0] = force.x;
    constants[1] = force.y;
    constants[2] = force.z;
    constants[3] = kStep;
    constants[4] = RandomUnit() * kRandomScale;
    constants[5] = 10.0f;  // flt_821089C0
    constants[6] = -5.0f;  // flt_82D8F52C
    const uint32_t count = std::min(membranes->membraneCount, kMaxMembranes);
    for (uint32_t i = 0; i < count; ++i)
    {
        const ModelMembrane& membrane = membranes->membranes[i];
        float* const c = &constants[8 + 8 * i];
        c[0] = membrane.restAcross;
        c[1] = membrane.restDown;
        c[2] = 1.0f / (membrane.stretchedAcross - membrane.restAcross);
        c[3] = 1.0f / (membrane.stretchedDown - membrane.restDown);
        c[4] = membrane.damping;
        c[5] = membrane.shortestRest;
        c[6] = membrane.springStrength;
        c[7] = membrane.maxPull;
    }
    const uint32_t vectors = 2 * (count + 1);
    D3DDevice_SetVertexShaderConstantF(device, 205, constants, vectors, ConstantMask(205, vectors));
    D3DDevice_SetVertexShaderConstantF(device, 225, &winds[0].x, 4, ConstantMask(225, 4));
    D3DDevice_SetTexture(device, 0, g_membraneNoiseTexture, 0x80000000);
    D3DDevice_BeginExport(device, 0, membranes->simulationBuffers[to], 0);
    D3DDevice_BeginExport(device, 1, membranes->simulationBuffers[2], 0);
    D3DDevice_DrawVertices(device, kPointList, 0, membranes->vertexCount);
    D3DDevice_EndExport(device, 1, membranes->simulationBuffers[2], 0);
    D3DDevice_EndExport(device, 0, membranes->simulationBuffers[to], 0);
}

// 0x822E6618. Rebuilds the membranes' matrices on the GPU from restBuffer and the points in simulationBuffers[index],
// exporting them to matrixBuffer at four elements a vertex.
void ModelMembranes_ReconstructMatrices(ModelMembranes* membranes, uint32_t index)
{
    D3DDevice* const device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_membraneMatrixVertexShader);
    D3DDevice_SetPixelShader(device, g_membraneDummyPixelShader);
    D3DDevice_SetStreamSource(device, 0, membranes->restBuffer, 0, 0, 1);
    D3DDevice_SetStreamSource(device, 1, membranes->simulationBuffers[index], 0, 0, 1);
    SetExportStream(&device->vertexConstants203To204[0], membranes->matrices, (membranes->vertexCount & 0x1FFFFF) << 2);
    device->dirtyVertexConstants |= 0x2000;

    // From c204, three rows per membrane; their w is uninitialised on the Xbox.
    float constants[kMaxMembranes * 3 * 4] = {};
    const uint32_t count = std::min(membranes->membraneCount, kMaxMembranes);
    for (uint32_t i = 0; i < count; ++i)
    {
        for (int row = 0; row < 3; ++row)
        {
            const Vec4& source = membranes->membranes[i].axes[row];
            float* const c = &constants[(3 * i + row) * 4];
            c[0] = source.x;
            c[1] = source.y;
            c[2] = source.z;
        }
    }
    D3DDevice_SetVertexShaderConstantF(device, 204, constants, count * 3, ConstantMask(204, count * 3));
    D3DDevice_BeginExport(device, 0, membranes->matrixBuffer, 0);
    D3DDevice_DrawVertices(device, kPointList, 0, membranes->vertexCount);
    D3DDevice_EndExport(device, 0, membranes->matrixBuffer, 0);
}

// 0x82243370. Steps the membranes eight times under gravity, the jittered wind and the players' wind sources, then
// rebuilds their matrices; once stepped, it's skipped while over 50 from the camera.
void ModelMembranes_Update(ModelMembranes* membranes, const Matrix44* transform)
{
    constexpr float kMaxDistance = 50.0f; // flt_8210387C
    constexpr float kAbsent = 1.0e8f;     // flt_8210A00C
    constexpr float kOffset = 1.1f;       // flt_820FEC78
    constexpr float kWindScale = 100.0f;  // flt_82000AD8
    constexpr int32_t kSteps = 8;

    if (!g_membraneMatrixVertexShader)
        ModelMembranes_InitResources();
    const Matrix44& t = *transform;
    if (membranes->hasStepped)
    {
        const Matrix44& view = g_viewportViews[0].isActive ? g_viewportViews[0].view : g_viewMatrix;
        const auto camera = [&view](int row) {
            return -(view.r[row].x * view.r[3].x + view.r[row].y * view.r[3].y + view.r[row].z * view.r[3].z);
        };
        const float dx = t.r[3].x - camera(0);
        const float dy = t.r[3].y - camera(1);
        const float dz = t.r[3].z - camera(2);
        if (std::sqrt(dx * dx + dy * dy + dz * dz) > kMaxDistance)
            return;
    }

    const Vec4 gravity{-(t.r[0].y * g_membraneGravity), -(t.r[1].y * g_membraneGravity), -(t.r[2].y * g_membraneGravity), 0.0f};
    D3DDevice* const device = g_device;
    const int32_t several = membranes->membraneCount > 1 ? 1 : 0;
    D3DDevice_SetShaderConstantB(device, 0, &several, 1);

    // c192 and c193: firstVertex of membranes 1 to 8; from c194, per membrane, its columns, the inverse, and its
    // columns and rows less 1.1.
    float constants[(2 + kMaxMembranes) * 4];
    const ModelMembrane* const entries = membranes->membranes;
    for (uint32_t k = 1; k <= 8; ++k)
        constants[k - 1] = membranes->membraneCount > k ? static_cast<float>(entries[k].firstVertex) : kAbsent;
    const uint32_t count = std::min(membranes->membraneCount, kMaxMembranes);
    for (uint32_t i = 0; i < count; ++i)
    {
        const float columns = static_cast<float>(entries[i].columns);
        float* const c = &constants[8 + 4 * i];
        c[0] = columns;
        c[1] = 1.0f / columns;
        c[2] = columns - kOffset;
        c[3] = static_cast<float>(entries[i].rows) - kOffset;
    }
    D3DDevice_SetVertexShaderConstantF(device, 192, constants, count + 2, ConstantMask(192, count + 2));

    // The transform's inverse, taking its scale as uniform: its rotation transposed over the squared scale.
    const float length = std::sqrt(t.r[2].x * t.r[2].x + (t.r[0].x * t.r[0].x + t.r[1].x * t.r[1].x));
    const float inverseLength = 1.0f / length;
    const float s = inverseLength * inverseLength;
    Matrix44 inverse;
    inverse.r[0] = {t.r[0].x * s, t.r[1].x * s, t.r[2].x * s, 0.0f};
    inverse.r[1] = {t.r[0].y * s, t.r[1].y * s, t.r[2].y * s, 0.0f};
    inverse.r[2] = {t.r[0].z * s, t.r[1].z * s, t.r[2].z * s, 0.0f};
    const Vec4& p = t.r[3];
    inverse.r[3] = {-(p.x * inverse.r[0].x + p.y * inverse.r[1].x + p.z * inverse.r[2].x),
                    -(p.x * inverse.r[0].y + p.y * inverse.r[1].y + p.z * inverse.r[2].y),
                    -(p.x * inverse.r[0].z + p.y * inverse.r[1].z + p.z * inverse.r[2].z), 1.0f};

    // Per player's source, in the model's space and times 100: its position with its strength as w, its direction.
    Vec4 winds[4] = {};
    for (int i = 0; i < 2; ++i)
    {
        const MembraneWindSource& source = g_membraneWind.sources[i];
        if (source.position.w <= 0.0f)
            continue;
        Vec4 position = TransformByRows(inverse, source.position, true);
        position.w = source.position.w;
        winds[2 * i] = ScaleVec(position, kWindScale);
        winds[2 * i + 1] = ScaleVec(TransformByRows(inverse, source.direction, false), kWindScale);
    }

    const float jitter = g_membraneWindJitter;
    const float strength = g_membraneWind.strength * g_membraneWindStrength;
    for (int32_t step = 0; step < kSteps; ++step)
    {
        const float jitter1 = (jitter + jitter) * RandomUnit() - jitter;
        const float jitter2 = (jitter + jitter) * RandomUnit() - jitter;
        const float jitter3 = (jitter + jitter) * RandomUnit() - jitter;
        const Vec4& base = g_membraneWind.direction;
        const Vec4 wind{base.x + jitter3, base.y + jitter2, base.z + jitter1, base.w};
        const float scale = 1.0f / std::sqrt(wind.x * wind.x + wind.y * wind.y + wind.z * wind.z);
        const Vec4 n{wind.x * scale, wind.y * scale, wind.z * scale, 0.0f};

        // The wind into the model's space by the transform's rotation, transposed.
        const float k = strength * strength;
        const Vec4 force{(t.r[0].x * n.x + t.r[0].y * n.y + t.r[0].z * n.z) * k + gravity.x,
                         (t.r[1].x * n.x + t.r[1].y * n.y + t.r[1].z * n.z) * k + gravity.y,
                         (t.r[2].x * n.x + t.r[2].y * n.y + t.r[2].z * n.z) * k + gravity.z,
                         (t.r[3].x * n.x + t.r[3].y * n.y + t.r[3].z * n.z) * k};
        ModelMembranes_Simulate(membranes, winds, ~membranes->writtenBuffer & 1u, membranes->writtenBuffer, force);
        membranes->writtenBuffer = membranes->writtenBuffer == 0 ? 1u : 0u;
    }
    ModelMembranes_ReconstructMatrices(membranes, ~membranes->writtenBuffer & 1u);
    membranes->hasStepped = 1;
}

// 0x822E32A0. Adds the model's lights to the world environment, keeping the handles; ones that don't fit are dropped.
void ModelInstance_AddLights(ModelInstance* instance, GameWorld* world)
{
    constexpr float kDefaultPeriod = 1.0f; // flt_82000C1C
    const ModelLights* lights = nullptr;
    if (instance->asset)
    {
        const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(instance->asset->parts));
        lights = static_cast<const ModelLights*>(chunks->chunks[kModelLightSlot]);
    }
    if (!lights)
    {
        instance->lightCount = 0;
        instance->lightHandles = nullptr;
        return;
    }
    WorldEnvironment* const environment = world->environment;
    instance->lightCount = lights->lightCount;
    if (!lights->lightCount)
        return;
    instance->lightHandles = static_cast<int32_t*>(Mem_Alloc(sizeof(int32_t) * lights->lightCount));
    const auto* const records = reinterpret_cast<const ModelLight*>(Caff_Pointer(lights->lights));
    int32_t added = 0;
    for (int32_t i = 0; i < lights->lightCount; ++i)
    {
        const ModelLight& record = records[i];
        const Vec4 color{record.colour[0], record.colour[1], record.colour[2], record.colour[3]};
        const Vec4 position{record.position[0], record.position[1], record.position[2], 0.0f};
        const int32_t handle =
            FxGravityGun_AddEntry(environment, &position, &color, record.innerRadius, record.radius, record.regionId);
        if (handle == -1)
        {
            --instance->lightCount;
            continue;
        }
        WorldEnvironmentLight* light = &environment->lights[environment->lightOfHandle[handle]];
        light->bone = record.bone;
        light->hasChanged = 1;
        if (record.coneAngle > 0.0f)
        {
            const Vec4 direction{record.direction[0], record.direction[1], record.direction[2], 0.0f};
            const float cosine = Math_PolynomialCos(record.coneAngle);
            light = &environment->lights[environment->lightOfHandle[handle]];
            light->coneCosine = cosine;
            light->direction = direction;
            light->localDirection = direction;
            light->hasChanged = 1;
        }
        if (record.changeKind)
        {
            const float random = RandomUnit();
            light = &environment->lights[environment->lightOfHandle[handle]];
            light->changeMode = record.changeKind;
            light->secondColor = Vec4{record.changeColour[0], record.changeColour[1], record.changeColour[2], record.changeColour[3]};
            light->changeTime = record.changePeriod > 0.0f ? record.changePeriod : kDefaultPeriod;
            light->changeProgress = random;
            light->hasChanged = 1;
        }
        instance->lightHandles[added++] = handle;
    }
}

// 0x822E2888. Places the instance's lights by the transform; with attachments set, those of its attachments' instances
// too, by their first frame. The Xbox places them once per frame the attachment has, always by the first.
void ModelInstance_PlaceLights(ModelInstance* instance, WorldEnvironment* environment, const Matrix44& transform,
                            int32_t attachments)
{
    for (int32_t i = 0; i < instance->lightCount; ++i)
        WorldEnvironment_UpdateLight(environment, instance->lightHandles[i], transform, instance);
    if (!attachments)
        return;
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        const ModelInstanceAttachment& attachment = instance->attachments[i];
        ModelInstance* const child = attachment.instance;
        if (attachment.firstChild || !child)
            continue;
        const int32_t frames = static_cast<int32_t>(attachment.lastFrame - attachment.firstFrame) + 1;
        for (int32_t frame = 0; frame < frames; ++frame)
        {
            for (int32_t k = 0; k < child->lightCount; ++k)
                WorldEnvironment_UpdateLight(environment, child->lightHandles[k], Matrix44_Multiply(*attachment.firstFrame, transform), child);
        }
    }
}

// 0x822E6FE0. The attachment with the name, else the first found under the attachments with flag 0x40000000.
ModelInstanceAttachment* ModelAttachments_FindByName(ModelInstance* instance, const char* name)
{
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        if (!std::strcmp(instance->attachments[i].name, name))
            return &instance->attachments[i];
    }
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        if (!(instance->attachments[i].flags & 0x40000000))
            continue;
        if (ModelInstanceAttachment* const found = ModelAttachments_FindByName(instance->attachments[i].instance, name))
            return found;
    }
    return nullptr;
}

// 0x822E70A8. Sets or clears flag 0x4000000 of each attachment, then of the attachments of those with 0x40000000.
void ModelAttachments_SetFullDetail(ModelInstance* instance, int32_t on)
{
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        uint32_t& flags = instance->attachments[i].flags;
        flags = (flags & ~0x4000000u) | ((static_cast<uint32_t>(on) << 26) & 0x4000000u);
    }
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        if (instance->attachments[i].flags & 0x40000000)
            ModelAttachments_SetFullDetail(instance->attachments[i].instance, on);
    }
}

namespace
{
Vec4 MinVec(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z, a.w < b.w ? a.w : b.w};
}

Vec4 MaxVec(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z, a.w > b.w ? a.w : b.w};
}

Vec4 Midpoint(const Vec4& a, const Vec4& b)
{
    return Vec4{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f, (a.w + b.w) * 0.5f};
}
} // namespace

// 0x82244020. The box min to max carried through the matrix, as the box around its corners.
void Matrix44_TransformAabb(const Matrix44& m, const Vec4& min, const Vec4& max, Vec4* outMin, Vec4* outMax)
{
    Vec4 low = m.r[3];
    Vec4 high = m.r[3];
    float* const lowOut = &low.x;
    float* const highOut = &high.x;
    for (int j = 0; j < 3; ++j)
    {
        for (int i = 0; i < 3; ++i)
        {
            const float axis = (&m.r[i].x)[j];
            const float a = (&min.x)[i] * axis;
            const float b = (&max.x)[i] * axis;
            lowOut[j] += a - b >= 0.0f ? b : a;
            highOut[j] += a - b >= 0.0f ? a : b;
        }
    }
    *outMin = low;
    *outMax = high;
}

// 0x82217040. Grows the attachment's boxes for the frame buffer by min to max, then sets their centres and radius.
void ModelAttachment_GrowBounds(ModelInstanceAttachment* attachment, int32_t buffer, const Vec4& min, const Vec4& max)
{
    attachment->addedLows[buffer] = MinVec(attachment->addedLows[buffer], min);
    attachment->addedHighs[buffer] = MaxVec(attachment->addedHighs[buffer], max);
    const Vec4 low = MinVec(attachment->baseLow, attachment->addedLows[buffer]);
    const Vec4 high = MaxVec(attachment->baseHigh, attachment->addedHighs[buffer]);
    attachment->bufferLows[buffer] = low;
    attachment->bufferHighs[buffer] = high;
    attachment->centre = Midpoint(low, high);
    const Vec4 d{high.x - low.x, high.y - low.y, high.z - low.z, 0.0f};
    attachment->bufferCentres[buffer] = Midpoint(low, high);
    // The Xbox takes the length from a reciprocal square root estimate.
    attachment->bufferRadii[buffer] = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z) * 0.5f;
}

namespace
{
float HalfLength(const Vec4& low, const Vec4& high)
{
    const float dx = high.x - low.x;
    const float dy = high.y - low.y;
    const float dz = high.z - low.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz) * 0.5f;
}
} // namespace

// 0x822E7848. Carries the attachments' vectors through the matrix as points, then each stepped attachment's own
// through its first frame.
void ModelAttachments_TransformCentres(ModelInstance* instance, const Matrix44* matrix)
{
    for (int32_t i = 0; i < instance->centreCount; ++i)
    {
        const Vec4 v = instance->centres[i];
        const Matrix44& m = *matrix;
        instance->centres[i] = Vec4{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x + m.r[3].x,
                                  v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y + m.r[3].y,
                                  v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z + m.r[3].z,
                                  v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w + m.r[3].w};
    }
    for (int32_t i = 0; i < instance->steppedCount; ++i)
    {
        const ModelInstanceAttachment* const attachment = instance->steppedAttachments[i];
        if (attachment->instance)
            ModelAttachments_TransformCentres(attachment->instance, attachment->firstFrame);
    }
}

// 0x822E7910. Sets each attachment's boxes from its model's bounds carried through each of its frames, and carries
// its model's boxes through them too; then the same for each attachment's own.
void ModelAttachments_ComputeBounds(ModelInstance* instance)
{
    constexpr float kMax = 3.4028235e38f;
    const Vec4 empty{kMax, kMax, kMax, 0.0f};
    const Vec4 inverted{-kMax, -kMax, -kMax, 0.0f};
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        ModelInstanceAttachment& attachment = instance->attachments[i];
        attachment.bufferLows[0] = empty;
        attachment.bufferHighs[0] = inverted;
        attachment.bufferLows[1] = empty;
        attachment.bufferHighs[1] = inverted;
        attachment.baseLow = empty;
        attachment.baseHigh = inverted;
        ModelInstance* const model = attachment.instance;
        const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
        const auto* const box = static_cast<const float*>(chunks->chunks[kModelBoundsSlot]);
        const Vec4 low{box[10], box[11], box[12], 0.0f};
        const Vec4 high{box[13], box[14], box[15], 0.0f};
        const Vec4 innerLow{box[16], box[17], box[18], 0.0f};
        const Vec4 innerHigh{box[19], box[20], box[21], 0.0f};
        for (const Matrix44* frame = attachment.firstFrame; frame <= attachment.lastFrame; ++frame)
        {
            Vec4 min;
            Vec4 max;
            Matrix44_TransformAabb(*frame, low, high, &min, &max);
            attachment.bufferLows[0] = MinVec(min, attachment.bufferLows[0]);
            attachment.bufferLows[1] = MinVec(min, attachment.bufferLows[1]);
            attachment.bufferHighs[1] = MaxVec(max, attachment.bufferHighs[1]);
            attachment.bufferHighs[0] = MaxVec(max, attachment.bufferHighs[0]);
            Matrix44_TransformAabb(*frame, innerLow, innerHigh, &min, &max);
            attachment.baseLow = MinVec(min, attachment.baseLow);
            attachment.baseHigh = MaxVec(max, attachment.baseHigh);

            // The Xbox carries the boxes through every frame in place, one after another.
            ModelBoxes* const boxes = model->objectState.boxes;
            for (uint32_t j = 0; boxes && j < boxes->boxCount; ++j)
            {
                ModelBox& modelBox = boxes->boxes[j];
                Matrix44_TransformAabb(*frame, modelBox.low, modelBox.high, &modelBox.low, &modelBox.high);
                modelBox.centre = Midpoint(modelBox.low, modelBox.high);
                modelBox.radius = HalfLength(modelBox.low, modelBox.high);
            }
        }
        if (innerLow.x >= innerHigh.x || innerLow.y >= innerHigh.y || innerLow.z >= innerHigh.z)
        {
            attachment.baseLow = empty;
            attachment.baseHigh = inverted;
        }
        attachment.bufferCentres[0] = Midpoint(attachment.bufferLows[0], attachment.bufferHighs[0]);
        attachment.bufferRadii[0] = HalfLength(attachment.bufferLows[0], attachment.bufferHighs[0]);
        attachment.bufferCentres[1] = Midpoint(attachment.bufferLows[1], attachment.bufferHighs[1]);
        attachment.bufferRadii[1] = HalfLength(attachment.bufferLows[1], attachment.bufferHighs[1]);
        attachment.centre = *attachment.startCentre;
        attachment.initialLow = attachment.bufferLows[0];
        attachment.initialHigh = attachment.bufferHighs[0];
    }
    // The Xbox checks the address of the child's 0x54, which is never null.
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        if (ModelInstance* const child = instance->attachments[i].instance)
            ModelAttachments_ComputeBounds(child);
    }
}

// 0x822E73E8. Places the instance's frames by the parent's, growing each attachment's boxes by its model's bounds when
// bounds is set, then places the attachments' own instances by their frames. The Xbox takes the instance's 0x54.
void ModelAttachments_Reset(ModelInstance* instance, const Matrix44* parent, bool bounds, int32_t buffer)
{
    for (int32_t i = 0; i < instance->frameCount; ++i)
        instance->frames[i] = Matrix44_Multiply(instance->localFrames[i], *parent);
    if (bounds)
    {
        for (int32_t i = 0; i < instance->frameCount; ++i)
        {
            ModelInstanceAttachment* const attachment = &instance->attachments[i];
            const auto* const chunks =
                reinterpret_cast<const ModelChunks*>(Caff_Pointer(attachment->instance->asset->parts));
            const auto* const box = static_cast<const float*>(chunks->chunks[kModelBoundsSlot]);
            const Vec4 low{box[10], box[11], box[12], 0.0f};
            const Vec4 high{box[13], box[14], box[15], 0.0f};
            Vec4 min;
            Vec4 max;
            Matrix44_TransformAabb(instance->frames[i], low, high, &min, &max);
            ModelAttachment_GrowBounds(attachment, buffer, min, max);
        }
    }
    // The Xbox checks the address of the child's 0x54, which is never null.
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        if (ModelInstance* const child = instance->attachments[i].instance)
            ModelAttachments_Reset(child, instance->attachments[i].firstFrame, false, 0);
    }
}

// 0x822E7640. Sets frame index to its own frame through the matrix, then through extra when given, and places the
// attachment's instance by it. The Xbox takes the instance's 0x54.
void ModelAttachments_PlaceFrame(ModelInstance* instance, const Matrix44* matrix, int32_t index, const Matrix44* extra,
                                int32_t buffer)
{
    Matrix44& frame = instance->frames[index];
    frame = Matrix44_Multiply(*matrix, instance->localFrames[index]);
    if (extra)
        frame = Matrix44_Multiply(frame, *extra);
    const ModelInstanceAttachment& attachment = instance->attachments[index];
    if (attachment.instance)
        ModelAttachments_Reset(attachment.instance, attachment.firstFrame, true, buffer);
}

// 0x82C4F430. A frame-strip UV transform: scaled by the strip, turned about the frame's corner, then moved to the
// frame. halfU and halfV set to 1 take half frames.
void RenderGraphEffects_BuildMatrixScaled(float u, float v, float w, float scaleU, float scaleV, float angle,
                                          int32_t halfU, int32_t halfV, Matrix44* out)
{
    constexpr float kFltMin = 1.1754944e-38f; // flt_820122C8
    if (scaleU == 0.0f)
        scaleU = kFltMin;
    if (scaleV == 0.0f)
        scaleV = kFltMin;
    const float halfFrameU = 0.5f / scaleU;
    float halfFrameV = 0.5f / scaleV;
    const float moveU = (halfU == 1 ? halfFrameU : 0.0f) + ((0.5f - halfFrameU) + -u);
    const float moveV = (halfV == 1 ? halfFrameV : 0.0f) + ((0.5f - halfFrameV) + -v);

    Matrix44 to;
    Matrix44 from;
    Matrix44 scale;
    Matrix_Translation(&to, 1.0f, 0.0f, 0.0f);
    Matrix_Translation(&from, -1.0f, -0.0f, 0.0f);
    Matrix_Scaling(&scale, halfU == 1 ? scaleU * 2.0f : scaleU,
                                                halfV == 1 ? scaleV * 2.0f : scaleV, 1.0f);
    Matrix_MultiplyReversed(&scale, &from, &scale);
    Matrix_MultiplyReversed(&to, &scale, &scale);

    const float pivotU = 1.0f - (halfU == 1 ? 0.0f : halfFrameU);
    if (halfV == 1)
        halfFrameV = 0.0f;
    Matrix44 turn;
    Matrix_Translation(&to, pivotU, halfFrameV, 0.0f);
    Matrix_Translation(&from, -pivotU, -halfFrameV, 0.0f);
    Matrix_RotationAxis(&turn, 'z', -angle);
    Matrix_MultiplyReversed(&turn, &from, &turn);
    Matrix_MultiplyReversed(&to, &turn, &turn);

    Matrix_Translation(out, moveU, -moveV, w);
    Matrix_MultiplyReversed(&turn, out, out);
    Matrix_MultiplyReversed(&scale, out, out);
}

// 0x8221AF80. Steps the emitter's offsets, frame and turns by their channels or speeds, wraps them, then builds its
// UV transform.
void RenderGraphEmitter_Update(const RenderGraphEmitterDesc* desc, RenderGraphEffects* effects,
                               RenderGraphEmitter* emitter, float dt)
{
    constexpr float kDegToRad = 0.017453292f; // flt_82000AC4
    constexpr float kTurnEpsilon = 1e-5f;     // flt_820062BC
    const auto step = [&](const float* channel, RenderGraphChannelRead read, float* value, float speed) {
        if (!channel)
            *value = speed * dt + *value;
        else if (read)
            *value = read(channel);
        else
            *value = *channel;
    };
    step(emitter->offsetUChannel, effects->channelReaders[0], &emitter->offsetU, emitter->speeds[0]);
    step(emitter->offsetVChannel, effects->channelReaders[1], &emitter->offsetV, emitter->speeds[1]);
    step(emitter->frameChannel, effects->channelReaders[2], &emitter->framePosition,
         static_cast<float>(emitter->frameDirection) * emitter->frameSpeed);
    step(emitter->uvTurnChannel, effects->channelReaders[3], &emitter->uvTurn, emitter->speeds[2]);
    step(emitter->turnXChannel, effects->channelReaders[4], &emitter->turnX, desc->turnSpeedX);
    step(emitter->turnYChannel, effects->channelReaders[5], &emitter->turnY, desc->turnSpeedY);

    const auto wrap = [](float* value, float low, float high, float span) {
        if (*value > high)
            *value -= span;
        else if (*value < low)
            *value += span;
    };
    wrap(&emitter->offsetU, -2.0f, 2.0f, 2.0f);
    wrap(&emitter->offsetV, -2.0f, 2.0f, 2.0f);
    wrap(&emitter->uvTurn, 0.0f, 360.0f, 360.0f);
    wrap(&emitter->turnX, 0.0f, 360.0f, 360.0f);
    wrap(&emitter->turnY, 0.0f, 360.0f, 360.0f);

    const float frames = static_cast<float>(desc->frameCount);
    float& position = emitter->framePosition;
    if (emitter->frameMode != 2)
    {
        if (desc->centresFrames)
        {
            const float half = 1.0f / (frames * 2.0f);
            if (position > desc->frameWrap - half)
                position -= desc->frameWrap;
            else if (position < -1.0f / (frames * 2.0f))
                position += desc->frameWrap;
        }
        else
        {
            wrap(&position, 0.0f, desc->frameWrap, desc->frameWrap);
        }
    }
    else if (desc->centresFrames)
    {
        const float half = 1.0f / (frames * 2.0f);
        if (position > desc->frameWrap - half && emitter->frameDirection == 1)
            emitter->frameDirection = -1;
        else if (position < half && emitter->frameDirection == -1)
            emitter->frameDirection = 1;
    }
    else if (position > desc->frameWrap && emitter->frameDirection == 1)
    {
        emitter->frameDirection = -1;
        position -= 1.0f / frames;
    }
    else if (position < 0.0f && emitter->frameDirection == -1)
    {
        emitter->frameDirection = 1;
        position += 1.0f / frames;
    }

    if (!desc->centresFrames)
    {
        emitter->frame = static_cast<int32_t>(frames * position);
        if (emitter->frame >= desc->frameCount)
            emitter->frame = desc->frameCount - 1;
        else if (emitter->frame < 0)
            emitter->frame = 0;
    }

    Matrix44* const out = &emitter->uvTransform;
    if (effects->asset->usesFrameStrip)
    {
        RenderGraphEffects_BuildMatrixScaled(emitter->offsetU, emitter->offsetV, position, desc->scaleU, desc->scaleV,
                                             emitter->uvTurn * kDegToRad, 0, 0, out);
        return;
    }
    if (emitter->uvTurn == 0.0f && emitter->turnY == 0.0f && emitter->turnX == 0.0f)
    {
        Matrix_Translation(out, emitter->offsetU, emitter->offsetV, position);
        return;
    }
    Matrix44 pivot;
    Matrix44 turn;
    Matrix44 axis;
    if (desc->turnsAboutCentre)
        Matrix_Translation(&pivot, -0.5f, -0.5f, 0.0f);
    else
        Matrix_Identity(&pivot);
    if (Math_Fabs(emitter->uvTurn) > kTurnEpsilon)
        Matrix_RotationAxis(&turn, 'z', emitter->uvTurn * kDegToRad);
    else
        Matrix_Identity(&turn);
    if (Math_Fabs(emitter->turnX) > kTurnEpsilon)
    {
        Matrix_RotationAxis(&axis, 'x', emitter->turnX * kDegToRad);
        Matrix_MultiplyReversed(&turn, &axis, &turn);
    }
    if (Math_Fabs(emitter->turnY) > kTurnEpsilon)
    {
        Matrix_RotationAxis(&axis, 'y', emitter->turnY * kDegToRad);
        Matrix_MultiplyReversed(&turn, &axis, &turn);
    }
    Matrix_MultiplyReversed(&turn, &pivot, &axis);
    if (desc->turnsAboutCentre)
    {
        Matrix_Translation(&pivot, 0.5f, 0.5f, 0.0f);
        Matrix_MultiplyReversed(&pivot, &axis, &turn);
    }
    else
    {
        Matrix_Copy(&axis, &turn);
    }
    Matrix44 move;
    Matrix_Translation(&move, emitter->offsetU, emitter->offsetV, position);
    Matrix_MultiplyReversed(&move, &turn, out);
}

// 0x8221AD00. Steps each emitter and writes its transform, transposed and scaled, to each of its targets.
void RenderGraphEffects_Update(RenderGraphEffects* effects, float dt)
{
    for (int32_t i = 0; i < effects->asset->emitterCount; ++i)
    {
        const auto* const desc =
            reinterpret_cast<const RenderGraphEmitterDesc*>(Caff_Pointer(effects->asset->emitterDescs)) + i;
        RenderGraphEmitter* const emitter = &effects->emitters[i];
        if (emitter->update)
            emitter->update(desc, effects, emitter, dt, emitter->updateContext);
        else
            RenderGraphEmitter_Update(desc, effects, emitter, dt);

        const auto* const targets = reinterpret_cast<const int32_t*>(Caff_Pointer(desc->matrixOffsets));
        const auto* const written = reinterpret_cast<const int32_t*>(Caff_Pointer(desc->writtenOffsets));
        for (int32_t j = 0; j < desc->targetCount; ++j)
        {
            auto* const m = reinterpret_cast<float*>(effects->outputBuffer + targets[j]);
            auto* const target = reinterpret_cast<Matrix44*>(m);
            if (effects->targetTransforms)
            {
                Matrix44 base;
                Matrix_Transpose(&emitter->uvTransform, target);
                Matrix_Transpose(reinterpret_cast<const Matrix44*>(effects->targetTransforms + targets[j]), &base);
                Matrix_MultiplyReversed(&base, target, target);
            }
            else
            {
                Matrix_Transpose(&emitter->uvTransform, target);
            }
            if (!effects->asset->usesFrameStrip)
            {
                m[0] *= desc->scaleU;
                m[4] *= desc->scaleV;
                m[1] *= desc->scaleU;
                m[5] *= desc->scaleV;
            }
            const float scale = effects->asset->uvScale;
            m[0] *= scale;
            m[4] *= scale;
            m[1] *= scale;
            m[5] *= scale;
            if (written[j] >= 0)
                effects->outputBuffer[written[j]] = 1;
        }
        const auto* const frames = reinterpret_cast<const int32_t*>(Caff_Pointer(desc->frameOffsets));
        for (int32_t j = 0; j < desc->frameOffsetCount; ++j)
            effects->outputBuffer[frames[j]] = static_cast<uint8_t>(emitter->frame);
    }
}

// 0x82BC49D8
int32_t RenderGraphEffects_FindEmitters(RenderGraphEffects* effects, const char* name, int32_t max, RenderGraphEmitter** out)
{
    int32_t found = 0;
    for (int32_t i = 0; i < effects->asset->emitterCount; ++i)
    {
        const auto* const desc =
            reinterpret_cast<const RenderGraphEmitterDesc*>(Caff_Pointer(effects->asset->emitterDescs)) + i;
        if (std::strcmp(reinterpret_cast<const char*>(Caff_Pointer(desc->name)), name) != 0)
            continue;
        if (found < max)
            out[found] = &effects->emitters[i];
        ++found;
    }
    return found;
}

// 0x82BC4A80
void RenderGraphEmitter_SetUpdate(RenderGraphEmitter* emitter, RenderGraphEmitterUpdate update, void* context)
{
    emitter->update = update;
    emitter->updateContext = context;
}

// 0x82BC4A90. Only an emitter with more than one frame.
void RenderGraphEmitter_SetFrame(RenderGraphEmitter* emitter, float frame)
{
    const int32_t frames = emitter->desc->frameCount;
    if (frames > 1)
        emitter->framePosition = (frame * 2.0f + 1.0f) / (static_cast<float>(frames) * 2.0f);
}

// 0x82BC4B58
void RenderGraphEmitter_SetUSpeed(RenderGraphEmitter* emitter, float speed)
{
    emitter->speeds[0] = speed;
}

// 0x82BC4B60
void RenderGraphEmitter_SetVSpeed(RenderGraphEmitter* emitter, float speed)
{
    emitter->speeds[1] = speed;
}

// 0x82BC4B68
void RenderGraphEmitter_SetTurnSpeed(RenderGraphEmitter* emitter, float speed)
{
    emitter->speeds[2] = speed;
}

// 0x82BC4B70
float RenderGraphEmitter_GetUSpeed(const RenderGraphEmitter* emitter)
{
    return emitter->speeds[0];
}

// 0x82BC4B78
float RenderGraphEmitter_GetVSpeed(const RenderGraphEmitter* emitter)
{
    return emitter->speeds[1];
}

// 0x82BC4B80
float RenderGraphEmitter_GetTurnSpeed(const RenderGraphEmitter* emitter)
{
    return emitter->speeds[2];
}

// 0x82219790. Steps the instance's effects, lights, membranes and attachments, then its tint pulse, which runs out
// once pulseUpdatesLeft counts down to 0.
void ModelInstance_Update(ModelInstance* instance, const Matrix44* transform, int32_t buffer, float dt)
{
    const float period = instance->pulsePeriod;
    const int32_t remaining = instance->pulseUpdatesLeft;
    const float position = instance->pulsePosition;
    const int32_t pulsing = instance->isPulsing;
    const float strength = instance->pulseStrength;

    auto* const graph = reinterpret_cast<RenderGraphInstance*>(instance->renderGraph);
    if (graph->effects)
        RenderGraphEffects_Update(graph->effects, dt);
    ModelLights_SetTransform(&instance->effects, transform);
    if (instance->membranes.membraneCount)
        ModelMembranes_Update(&instance->membranes, transform);
    ModelAttachments_Update(instance, transform, buffer, dt);

    if (remaining == 0)
    {
        instance->isPulsing = 0;
        instance->tintPulses = 0;
        instance->pulseStrength = 0.0f;
        reinterpret_cast<RenderGraphInstance*>(instance->renderGraph)->tintPulse = 0.0f;
        return;
    }
    if (pulsing)
    {
        float next = (1.0f / period) * dt + position;
        if (next >= 1.0f)
            next = 0.0f;
        instance->pulsePosition = next;
        const float pulse = (1.0f - Math_PolynomialCos(next * 6.2831855f)) * 0.475f + 0.05f;
        reinterpret_cast<RenderGraphInstance*>(instance->renderGraph)->tintPulse = pulse * strength;
    }
    else
    {
        reinterpret_cast<RenderGraphInstance*>(instance->renderGraph)->tintPulse = strength;
    }
    if (remaining > 0)
        instance->pulseUpdatesLeft = remaining - 1;
}

// 0x822198D0. Updates each shown attachment's instance by its frame, or at centre while firstChild is set, then steps
// its animation player into its instance's bones. The Xbox takes the instance's 0x54.
void ModelAttachments_Update(ModelInstance* instance, const Matrix44* transform, int32_t buffer, float dt)
{
    for (int32_t i = 0; i < instance->steppedCount; ++i)
    {
        ModelInstanceAttachment* const attachment = instance->steppedAttachments[i];
        ModelInstance* const child = attachment->instance;
        if (child->needsUpdate || child->tintPulses)
        {
            Matrix44 frame;
            if (attachment->firstChild)
            {
                frame = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
                frame.r[3] = Vec4{attachment->centre.x, attachment->centre.y, attachment->centre.z, 1.0f};
            }
            else
            {
                frame = Matrix44_Multiply(*attachment->firstFrame, *transform);
            }
            ModelInstance_Update(child, &frame, buffer, dt);
        }
        if (AnimPlayer* const player = attachment->animPlayer)
        {
            AnimPlayer_Step(player, dt);
            AnimPlayer_ComputePose(attachment->animPlayer);
            auto* const bones = static_cast<EntityBones*>(attachment->instance->boneSlots[buffer]);
            AnimPlayer_ApplyToModel(attachment->animPlayer, bones->hasNoBones ? nullptr : bones->matrices);
        }
    }
}

// 0x822E5620. Only while the active world has an effect manager.
void ModelLights_SetTransform(ModelInstanceEffects* effects, const Matrix44* transform)
{
    const GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!world || !world->effectManager || !effects->effects || !effects->effectCount)
        return;
    for (uint32_t i = 0; i < effects->effectCount; ++i)
    {
        Effect* const effect = effects->effects[i];
        if (effect)
        {
            effect->transform = *transform;
            effect->transformChanged = 1;
        }
    }
}
