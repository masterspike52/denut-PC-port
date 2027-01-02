#include "game/kept_draws.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <deque>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "core/caff.h"
#include "game/asset_handlers.h"
#include "game/draw_context.h"
#include "game/fur.h"
#include "game/model_instance.h"
#include "game/occlusion.h"
#include "game/render_graph_sets.h"
#include "render/device.h"
#include "render/flat_map.h"
#include "render/kept_models.h"
#include "render/material.h"
#include "render/ray_surface.h"
#include "render/render_states.h"
#include "render/renderer.h"
#include "render/shine.h"

using namespace render;

namespace
{
constexpr int32_t kBlendColourPass = 3; // its items have a blend colour each
constexpr int32_t kFurPass = 4;
constexpr uint32_t kBoneStream = 10;
constexpr uint32_t kMaterialRegisters = 128; // what's above in a material are its literals
constexpr uint32_t kFirstSharedRegister = 28; // of the pixel shaders': the ones before are the items' own
constexpr uint32_t kFirstInstanceSampler = 9; // from here on DrawContext_BindInstanceTextures and the passes set them
constexpr uint32_t kPaintRegister = 69;
constexpr uint32_t kWorldRegister = 120;
constexpr uint32_t kBatchRegister = 132;
constexpr uint32_t kMostCopies = 40;
constexpr uint32_t kMostMatrices = sizeof(DrawContext::matrices) / sizeof(Matrix44);

constexpr uint32_t kAddressBits = 0xFC00; // of a sampler's fetch word 0, which items set
constexpr uint32_t kLevelBits = 0x3FC;    // and of word 4

constexpr uint32_t kMostValueVariants = 6; // with more, the material's values go with each draw
constexpr size_t kMostVariants = 48;
constexpr uint64_t kForgottenFrames = 2000; // items that weren't drawn for so long go
constexpr size_t kLeastSweep = 4096;        // but not while there are only this many

template <typename T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

enum class Source : uint8_t
{
    Device,
    Instance, // of the graph
    Model,    // the same for all instances
};

struct RegisterFrom
{
    Source source;
    uint32_t reg;
    uint32_t data; // the values' address, or for the instance's that of the word with their offset
    uint32_t at;   // the register's place among them
};

struct FixedRegister
{
    RegisterFrom from;
    float values[4]; // as they were
};

struct Variant
{
    uint64_t key;
    KeptModel* model;
    uint64_t frame; // the last that drew it
};

uint64_t Mix(uint64_t hash, uint64_t value)
{
    hash = (hash ^ value) * 0x9E3779B97F4A7C15ull;
    return hash ^ (hash >> 32);
}
} // namespace

// What a draw item is as a kept model, or as several when its instances differ.
struct KeptItem
{
    RenderGraphDrawItem item{};
    uint32_t revisions[2] = {}; // the vertices' and the indices'
    uint64_t frame = UINT64_MAX; // the last that it was looked at in
    bool isKept = false;
    bool changesFixed = false; // the game has written to its fixed registers, so they're read each time
    bool isOnlyForRays = false; // it has blend shapes, mostly a face's: rays get it without those, and it's not drawn kept

    KeptVertexData vertexData{};
    const Program* pixel = nullptr;
    const MaterialData* material = nullptr;
    std::vector<FixedRegister> fixed[2]; // by stage
    std::vector<RegisterFrom> own;       // that go with its place
    std::vector<RegisterFrom> values;    // that the material is worked out from
    const GraphTextureBinding* textures[kMaterialReads] = {}; // null for the device's

    bool isSteady = false; // all instances have the same textures and values
    bool bringsMaterial = false;
    uint32_t valueVariants = 0;
    std::vector<Variant> variants;
    KeptModel* chosen = nullptr; // the last, and what for
    uint64_t chosenFrame = 0;
    uint64_t chosenSamplers = 0;

    std::shared_ptr<const ModelMesh> mesh; // or null, for good when knowsMesh is set
    bool knowsMesh = false;
    std::optional<bool> castsShadow; // once it's asked for
};

struct KeptPlace
{
    const float (*rows)[4];
    uint32_t count;
};

namespace
{
// A thread's items. Each has its own, as they'd wait for each other otherwise.
class Items
{
public:
    static Items& OfThread()
    {
        thread_local Items* const items = new Items; // never destroyed, as draws may still come
        return *items;
    }

    KeptItem& Get(uint32_t address)
    {
        if (const auto found = m_items.find(address); found != m_items.end())
            return *found->second;
        ++m_count;
        return *m_items.insert_or_assign(address, std::make_unique<KeptItem>()).first->second;
    }

    void Retire(KeptModel* model) { m_retired.emplace_back(m_frame, model); }

    void RetireAll(KeptItem& item)
    {
        for (const Variant& variant : item.variants)
            Retire(variant.model);
        item.variants.clear();
        item.valueVariants = 0;
        item.chosen = nullptr;
    }

    void BeginFrame(uint64_t frame)
    {
        if (frame == m_frame)
            return;
        m_frame = frame;
        if (m_count > m_sweepAt)
        {
            m_items.EraseIf(
                [&](auto& entry)
                {
                    KeptItem& item = *entry.second;
                    if (item.frame == UINT64_MAX || frame - item.frame < kForgottenFrames)
                        return false;
                    RetireAll(item);
                    --m_count;
                    return true;
                });
            m_sweepAt = std::max(kLeastSweep, 2 * m_count);
        }
        std::vector<KeptModel*> dropped;
        for (; !m_retired.empty() && frame - m_retired.front().first > kKeptFrames; m_retired.pop_front())
            dropped.push_back(m_retired.front().second);
        DropModels(std::move(dropped));
    }

private:
    FlatMap<uint32_t, std::unique_ptr<KeptItem>> m_items; // by the draw items' addresses
    size_t m_count = 0;
    size_t m_sweepAt = kLeastSweep;
    std::deque<std::pair<uint64_t, KeptModel*>> m_retired; // from which frame on
    uint64_t m_frame = 0;
};

// The rows that a context's matrices make, which all items without registers of their own share.
struct Places
{
    const float (*motion)[4] = nullptr; // the device's
    uint32_t serial = 1;
    uint32_t serials[kMostMatrices] = {};
    KeptPlace places[kMostMatrices];
};

Places& ThreadPlaces()
{
    thread_local const std::unique_ptr<Places> places = std::make_unique<Places>();
    return *places;
}

const float* ValuesOf(const RegisterFrom& from, uint32_t instance, const float* device)
{
    if (from.source == Source::Device)
        return device + size_t{from.reg} * 4;
    const uint32_t address = from.source == Source::Instance ? *CaffAt<const uint32_t>(from.data) + instance : from.data;
    return CaffAt<const float>(address) + size_t{from.at} * 4;
}

bool Covers(std::span<const GraphConstantBinding> bindings, uint32_t first, uint32_t end)
{
    return std::any_of(bindings.begin(), bindings.end(), [&](const GraphConstantBinding& binding)
                       { return binding.count && binding.reg < end && binding.reg + binding.count > first; });
}

// What an item binds of a stage's constants. The indirect ones are set last, so they win.
struct StageBindings
{
    std::span<const GraphConstantBinding> direct;
    std::span<const GraphConstantBinding> indirect;

    bool Cover(uint32_t first, uint32_t end) const { return Covers(direct, first, end) || Covers(indirect, first, end); }

    RegisterFrom Find(uint32_t reg) const
    {
        const auto in = [&](std::span<const GraphConstantBinding> bindings, Source source, RegisterFrom* out)
        {
            for (size_t i = bindings.size(); i-- > 0;)
            {
                const GraphConstantBinding& binding = bindings[i];
                if (reg < binding.reg || reg - binding.reg >= binding.count)
                    continue;
                *out = {source, reg, binding.data, reg - binding.reg};
                return true;
            }
            return false;
        };
        RegisterFrom from{Source::Device, reg, 0, 0};
        if (!in(indirect, Source::Instance, &from))
            in(direct, Source::Model, &from);
        return from;
    }
};

// Works out what a draw item is as a kept model.
class ItemReader
{
public:
    ItemReader(KeptItem& kept, const RenderGraphInstance& graph) : m_kept(kept), m_graph(graph) {}

    bool Read()
    {
        const RenderGraphDrawItem& item = m_kept.item;
        m_kept.isOnlyForRays = item.extraStreams && CaffAt<const uint32_t>(item.extraStreams)[1];
        if (m_kept.isOnlyForRays && !TracesRays())
            return false;
        if (item.shaderConstants)
        {
            const auto& set = *CaffAt<const GraphConstantSet>(item.shaderConstants);
            if (std::max({set.vertexCount, set.vertexIndirectCount, set.pixelCount, set.pixelIndirectCount}) >
                kGraphConstantBindings)
                return false;
            m_bindings[kVertexConstants] = {{set.vertex, set.vertexCount}, {set.vertexIndirect, set.vertexIndirectCount}};
            m_bindings[kPixelConstants] = {{set.pixel, set.pixelCount}, {set.pixelIndirect, set.pixelIndirectCount}};
        }
        return m_kept.revisions[0] && m_kept.revisions[1] && ReadVertexShader() && ReadPixelShader();
    }

private:
    bool ReadVertexShader()
    {
        static const Program* const common = FindProgram("model_vertex");
        const uint32_t address = m_kept.item.vertexShader;
        const auto* const shader =
            address ? CaffAt<const D3DVertexShader>(*CaffAt<const uint32_t>(address)) : nullptr;
        if (!shader || shader->program != common || !shader->data)
            return false;
        KeptVertexData& kept = m_kept.vertexData;
        kept.data = *static_cast<const ModelVertexData*>(shader->data);
        ModelVertexData& data = kept.data;
        const uint32_t perDraw = static_cast<const RenderGraphPasses*>(m_graph.passes)->matricesPerDraw;
        const bool isBatched = perDraw > 1;
        if (std::exchange(data.shapes, 0) && !m_kept.isOnlyForRays)
            return false;
        if (data.clipRow != m_graph.graph->worldViewRegister || (data.batched != 0) != isBatched ||
            perDraw > kMostCopies)
            return false;

        const StageBindings& bindings = m_bindings[kVertexConstants];
        if (bindings.Cover(25, 26) || (data.push != kNoModelNumber && bindings.Cover(26, 28)) ||
            (data.lean != 0.0f && bindings.Cover(33, 36)) || bindings.Cover(kWorldRegister, kWorldRegister + 4) ||
            bindings.Cover(data.clipRow, data.clipRow + 4) || (isBatched && bindings.Cover(kBatchRegister, kFloatRegisters)))
            return false;

        if (data.push != kNoModelNumber && !Renumber(1, &data.push))
            return false;
        for (ModelOutputData& output : data.outputs)
        {
            for (uint32_t& places : output.places)
            {
                uint32_t row = places >> 8;
                if (output.kind != ModelOutputKind::Places || row == kNoModelNumber)
                    continue;
                if (!Renumber(2, &row))
                    return false;
                places = (places & 0xFF) | row << 8;
            }
        }
        return true;
    }

    bool IsFixed(const RegisterFrom& from) const { return from.source == Source::Model && !m_kept.changesFixed; }

    void AddFixed(uint32_t stage, const RegisterFrom& from)
    {
        FixedRegister fixed{from, {}};
        std::memcpy(fixed.values, ValuesOf(from, 0, nullptr), sizeof(fixed.values));
        m_kept.fixed[stage].push_back(fixed);
    }

    // Gives the first of some registers its number in a kept model, or false when there's no room for them.
    bool Renumber(uint32_t count, uint32_t* reg)
    {
        for (const Renumbered& known : m_renumbered)
        {
            if (known.reg == *reg && known.count >= count)
            {
                *reg = known.number;
                return true;
            }
        }
        RegisterFrom from[2];
        bool isFixed = true;
        for (uint32_t i = 0; i < count; ++i)
        {
            from[i] = m_bindings[kVertexConstants].Find(*reg + i);
            isFixed &= IsFixed(from[i]);
        }
        std::vector<FixedRegister>& fixed = m_kept.fixed[kVertexConstants];
        const auto first = static_cast<uint32_t>(isFixed ? fixed.size() : m_kept.own.size());
        if (first + count > (isFixed ? kKeptFixedConstants : kKeptMostOwnRows) || *reg + count > kFloatRegisters)
            return false;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (!isFixed)
            {
                m_kept.own.push_back(from[i]);
                continue;
            }
            AddFixed(kVertexConstants, from[i]);
            std::memcpy(m_kept.vertexData.fixedConstants[first + i], fixed.back().values, sizeof(fixed.back().values));
        }
        const uint32_t number = isFixed ? kKeptFixedNumber + first : kKeptMovingNumber + kKeptOwnRow + first;
        m_renumbered.push_back({*reg, count, number});
        *reg = number;
        return true;
    }

    bool ReadPixelShader()
    {
        const uint32_t address = m_kept.item.pixelShader;
        const auto* const shader =
            address ? CaffAt<const D3DPixelShader>(*CaffAt<const uint32_t>(address)) : nullptr;
        m_kept.isSteady = true;
        if (!shader || !shader->program)
            return true;
        if (!shader->data || m_bindings[kPixelConstants].Cover(kFirstSharedRegister, kFloatRegisters))
            return false;
        const auto& material = *static_cast<const MaterialData*>(shader->data);
        m_kept.pixel = shader->program;
        m_kept.material = &material;
        return ReadTextures(material) && ReadValues(material);
    }

    bool ReadTextures(const MaterialData& material)
    {
        std::span<const GraphTextureBinding> bindings;
        if (m_kept.item.textures)
        {
            const auto* const words = CaffAt<const uint32_t>(m_kept.item.textures);
            bindings = {reinterpret_cast<const GraphTextureBinding*>(words + 2), words[0]};
        }
        const auto* const textures = CaffAt<const uint32_t>(m_graph.graph->textures);
        for (const GraphTextureBinding& binding : bindings)
        {
            if (binding.sampler >= kFirstSharedSlot)
                return false;
        }
        for (uint32_t i = 0; i < material.readCount; ++i)
        {
            const uint8_t sampler = material.reads[i].constant;
            if (sampler >= kFirstSharedSlot)
                return false;
            for (const GraphTextureBinding& binding : bindings)
            {
                if (binding.sampler == sampler)
                    m_kept.textures[i] = &binding;
            }
            if (!m_kept.textures[i])
            {
                m_kept.isSteady = false;
                continue;
            }
            for (const uint16_t texture : {m_kept.textures[i]->texture, m_kept.textures[i]->fallbackTexture})
            {
                const auto* const asset = CaffAt<const TextureAsset>(textures[texture]);
                if (asset && asset->kind == static_cast<int32_t>(kFrameListTexture))
                    m_kept.isSteady = false;
            }
        }
        return true;
    }

    bool ReadValues(const MaterialData& material)
    {
        bool seen[kMaterialRegisters] = {};
        const auto add = [&](const MaterialValueData& value)
        {
            for (const uint8_t reg : value.registers)
            {
                if (value.scale == 0.0f || reg >= kMaterialRegisters || std::exchange(seen[reg], true))
                    continue;
                const RegisterFrom from = m_bindings[kPixelConstants].Find(reg);
                if (IsFixed(from))
                    AddFixed(kPixelConstants, from);
                else
                    m_kept.values.push_back(from);
            }
        };
        for (const MaterialLayerData& layer : std::span(material.layers, material.layerCount))
        {
            add(layer.term.scale);
            add(layer.term.offset);
            add(layer.mask.scale);
            add(layer.mask.offset);
        }
        m_kept.isSteady &= m_kept.values.empty();
        return true;
    }

    struct Renumbered
    {
        uint32_t reg;
        uint32_t count;
        uint32_t number;
    };

    KeptItem& m_kept;
    const RenderGraphInstance& m_graph;
    StageBindings m_bindings[2]; // by stage
    std::vector<Renumbered> m_renumbered;
};

// The first address of an item's vertex stream or index buffer set.
template <typename Buffer>
const Buffer* BufferOf(uint32_t set)
{
    return CaffAt<const Buffer>(*CaffAt<const uint32_t>(set));
}

bool HasChangedFixed(const KeptItem& kept)
{
    for (const std::vector<FixedRegister>& registers : kept.fixed)
    {
        for (const FixedRegister& fixed : registers)
        {
            if (std::memcmp(fixed.values, ValuesOf(fixed.from, 0, nullptr), sizeof(fixed.values)) != 0)
                return true;
        }
    }
    return false;
}

// Whether the graph draws the same triangles into the shadow maps: passes 5 and 6 are those for it. Characters can have a
// simpler body for that, which stands for all of theirs.
bool CastsShadow(const RenderGraphDrawItem& item, const RenderGraphInstance& graph, bool isCharacter)
{
    const auto* const indices = BufferOf<D3DIndexBuffer>(item.indexBuffer);
    for (const RenderGraphPass& pass : std::span(static_cast<const RenderGraphPasses*>(graph.passes)->passes + 5, 2))
    {
        for (const auto& entry : std::span(CaffAt<const RenderGraphDrawEntry>(pass.entries), pass.entryCount))
        {
            for (const auto& other : std::span(CaffAt<const RenderGraphDrawItem>(entry.items), entry.itemCount))
            {
                if (isCharacter || BufferOf<D3DIndexBuffer>(other.indexBuffer) == indices)
                    return true;
            }
        }
    }
    return false;
}

// Once a frame: another model can have come to the item's address, or the game can have changed what it leads to.
void Look(KeptItem& kept, const RenderGraphDrawItem& item, const RenderGraphInstance& graph, uint64_t frame)
{
    kept.frame = frame;
    const auto* const vertices = BufferOf<D3DVertexBuffer>(item.vertexStream);
    const auto* const indices = BufferOf<D3DIndexBuffer>(item.indexBuffer);
    const uint32_t revisions[2] = {vertices ? vertices->revision : 0, indices ? indices->revision : 0};
    const bool isKnown = !std::memcmp(&kept.item, &item, sizeof(item)) &&
                         std::equal(std::begin(revisions), std::end(revisions), kept.revisions);
    const bool changesFixed = isKnown && (kept.changesFixed || HasChangedFixed(kept));
    if (isKnown && changesFixed == kept.changesFixed)
        return;
    Items::OfThread().RetireAll(kept);
    kept = {};
    kept.item = item;
    std::copy(std::begin(revisions), std::end(revisions), kept.revisions);
    kept.frame = frame;
    kept.changesFixed = changesFixed;
    kept.isKept = ItemReader(kept, graph).Read();
}

// As DrawContext_BindTextureSet binds it. firstLevel is the most detailed one to use.
D3DTexture* TextureOf(const GraphTextureBinding& binding, const RenderGraphInstance& graph, uint32_t set,
                      uint32_t* firstLevel)
{
    const auto* const textures = CaffAt<const uint32_t>(graph.graph->textures);
    const auto* const first = CaffAt<const TextureAsset>(textures[binding.texture]);
    const auto* chosen = CaffAt<const TextureAsset>(textures[binding.fallbackTexture]);
    *firstLevel = 1;
    if (first && first->levelCount == chosen->levelCount)
    {
        chosen = first;
        *firstLevel = 0;
    }
    if (chosen->kind != static_cast<int32_t>(kFrameListTexture))
        return CaffAt<D3DTexture>(chosen->textureHeader);
    const uint32_t block = *CaffAt<const uint32_t>(CaffAt<const uint32_t>(set)[1]) + Caff_Address(graph.graphData);
    const uint8_t frame = CaffAt<const uint8_t>(CaffAt<const uint32_t>(block)[3])[binding.sampler];
    return CaffAt<D3DTexture>(CaffAt<const uint32_t>(chosen->textureHeader)[frame]);
}

// A read's texture and sampler, as the device would have them.
struct BoundRead
{
    const D3DTexture* texture;
    uint32_t words[kFetchWords];
};

// The items that the pass has drawn so far, the current one last.
std::vector<const RenderGraphDrawItem*>& DrawnItems()
{
    thread_local std::vector<const RenderGraphDrawItem*> items;
    return items;
}

// What the last item to bind the sampler has there, or null. An item that reads one it doesn't bind gets that.
const GraphTextureBinding* LastBinding(uint32_t sampler, uint32_t* set)
{
    const std::vector<const RenderGraphDrawItem*>& items = DrawnItems();
    for (size_t i = items.size(); i-- > 0;)
    {
        if (!items[i]->textures)
            continue;
        const auto* const words = CaffAt<const uint32_t>(items[i]->textures);
        const std::span bindings(reinterpret_cast<const GraphTextureBinding*>(words + 2), words[0]);
        const auto found = std::find_if(bindings.begin(), bindings.end(), [&](const GraphTextureBinding& binding)
                                        { return binding.sampler == sampler; });
        if (found == bindings.end())
            continue;
        *set = items[i]->textures;
        return &*found;
    }
    return nullptr;
}

BoundRead StateOf(const KeptItem& kept, uint32_t read, const RenderGraphInstance& graph, const DeviceImpl& device,
                  bool isFur)
{
    const uint32_t sampler = kept.material->reads[read].constant;
    BoundRead state{&device.textures[sampler], {}};
    std::copy_n(device.fetchConstants[sampler], kFetchWords, state.words);
    const GraphTextureBinding* binding = kept.textures[read];
    uint32_t set = kept.item.textures;
    if (!binding && sampler < kFirstInstanceSampler)
        binding = LastBinding(sampler, &set);
    if (!binding)
        return state;
    uint32_t firstLevel = 0;
    D3DTexture* const texture = TextureOf(*binding, graph, set, &firstLevel);
    state.texture = isFur ? Fur_StackFor(texture) : texture;
    state.words[0] = (state.words[0] & ~kAddressBits) | (binding->addressU & 7) << 10 | (binding->addressV & 7) << 13;
    if (state.texture && state.texture->levels)
    {
        const uint32_t last = std::min<uint32_t>(device.lastLevels[sampler], state.texture->levels - 1u);
        state.words[4] = (state.words[4] & ~kLevelBits) | firstLevel << 2 | last << 6;
    }
    return state;
}

// The registers that a material is worked out from, by their numbers.
using MaterialRegisters = float[kMaterialRegisters][4];

void ReadRegisters(const KeptItem& kept, uint32_t instance, const float* device, MaterialRegisters& registers)
{
    static constexpr float kNoPaint[4] = {0.0f, 1.0f, 0.0f, 1.0f}; // what a material takes for all amounts up to 0
    for (const FixedRegister& fixed : kept.fixed[kPixelConstants])
        std::memcpy(registers[fixed.from.reg], fixed.values, sizeof(fixed.values));
    for (const RegisterFrom& from : kept.values)
    {
        const float* const values = ValuesOf(from, instance, device);
        const bool isNoPaint = from.reg == kPaintRegister && !(values[0] > 0.0f);
        std::memcpy(registers[from.reg], isNoPaint ? kNoPaint : values, sizeof(registers[0]));
    }
}

KeptModel* MakeModel(const KeptItem& kept, std::span<const BoundRead> reads, const MaterialRegisters& registers)
{
    auto* const model = new KeptModel{};
    model->vertexData = kept.vertexData;
    model->vertices = *BufferOf<D3DVertexBuffer>(kept.item.vertexStream);
    model->indices = *BufferOf<D3DIndexBuffer>(kept.item.indexBuffer);
    model->pixel = kept.pixel;
    if (!kept.material)
        return model;
    model->readsShadows = kept.material->shadowed != 0;
    if (TracesRays())
    {
        model->averages = std::make_unique<TextureAverage[]>(reads.size());
        for (size_t i = 0; i < reads.size(); ++i)
        {
            if (reads[i].texture)
                model->averages[i] = TextureAverage_Of(*reads[i].texture);
        }
    }
    model->readCount = static_cast<uint32_t>(reads.size());
    if (!kept.bringsMaterial)
    {
        MaterialConstants material{};
        ShineMaterial shine{};
        model->materialBytes = WorkOutMaterial(*kept.material, registers, &material);
        model->material = std::make_unique_for_overwrite<std::byte[]>(model->materialBytes);
        std::memcpy(model->material.get(), &material, model->materialBytes);
        model->isShiny = WorkOutShine(*kept.material, material, &shine);
        if (model->isShiny)
            model->shine = std::make_unique<const ShineMaterial>(shine);
        if (TracesRays())
            model->raySurface = std::make_unique<const RaySurface>(
                WorkOutRaySurface(model->vertexData, kept.material, &material, model->Averages()));
        if (TracesRays() && model->isShiny && DropSurroundings(*kept.material, &material))
        {
            model->bareMaterial = std::make_unique_for_overwrite<std::byte[]>(model->materialBytes);
            std::memcpy(model->bareMaterial.get(), &material, model->materialBytes);
        }
        model->averages.reset(); // they're in the surface now
    }
    model->textures = std::make_unique<TextureFetch[]>(reads.size());
    model->samplers = std::make_unique<SamplerFetch[]>(reads.size());
    for (uint8_t i = 0; i < reads.size(); ++i)
    {
        const MaterialReadData& read = kept.material->reads[i];
        model->textures[i] = {TextureUseOf(read, i), i, reads[i].texture ? *reads[i].texture : D3DTexture{}};
        model->samplers[i].use = {i, read.constant};
        std::copy_n(reads[i].words, kFetchWords, model->samplers[i].fetch.words);
        model->hasLive |= model->textures[i].texture.d3dFormat != 0;
    }
    return model;
}

float (*NewRows(Arena& arena, uint32_t count))[4]
{
    return static_cast<float (*)[4]>(arena.Allocate(size_t{count} * 4 * sizeof(float)));
}

// The rows of copies matrices from first on, or without copies of that one: as DrawContext_SetObjectMatrix sets them, but
// with a batch's copies behind.
KeptPlace FindPlace(const DrawContext& context, Arena& arena, uint32_t first, uint32_t copies)
{
    Places& places = ThreadPlaces();
    KeptPlace& place = places.places[first];
    if (std::exchange(places.serials[first], places.serial) == places.serial)
        return place;
    const uint32_t count = kKeptOwnRow + 3 * copies;
    float (*const rows)[4] = NewRows(arena, count);
    const Matrix44& matrix = context.matrices[first];
    const Matrix44 toWorld = copies ? Matrix44_Scaling(1.0f, 1.0f, 1.0f) : Matrix44_Transpose(matrix);
    const Matrix44 toScreen =
        Matrix44_Transpose(copies ? context.viewProjection : Matrix44_Multiply(matrix, context.viewProjection));
    std::memcpy(rows, &toWorld, kKeptScreenRow * sizeof(rows[0]));
    std::memcpy(rows + kKeptScreenRow, &toScreen, sizeof(toScreen));
    const auto n = static_cast<float>(std::max(context.matricesPerDraw, 1));
    const float batch[4] = {1.0f / n, -n, static_cast<float>(kKeptOwnRow), 3.0f};
    std::memcpy(rows + kKeptBatchRow, batch, sizeof(batch));
    if (places.motion)
        std::memcpy(rows + kKeptMotionRow, places.motion, 4 * sizeof(rows[0]));
    else
        std::memset(rows + kKeptMotionRow, 0, 4 * sizeof(rows[0]));
    for (uint32_t i = 0; i < copies; ++i)
        std::memcpy(rows + kKeptOwnRow + size_t{i} * 3, &context.matrices[first + i], 3 * sizeof(rows[0]));
    place = {rows, count};
    return place;
}

// The same with the values of an item's own registers between.
KeptPlace AddOwnRows(const KeptPlace& place, const KeptItem& kept, uint32_t instance, const float* device, Arena& arena)
{
    const auto own = static_cast<uint32_t>(kept.own.size());
    float (*const rows)[4] = NewRows(arena, place.count + own);
    std::memcpy(rows, place.rows, kKeptOwnRow * sizeof(rows[0]));
    rows[kKeptBatchRow][2] = static_cast<float>(kKeptOwnRow + own);
    for (uint32_t i = 0; i < own; ++i)
        std::memcpy(rows + kKeptOwnRow + i, ValuesOf(kept.own[i], instance, device), sizeof(rows[0]));
    std::memcpy(rows + kKeptOwnRow + own, place.rows + kKeptOwnRow, (place.count - kKeptOwnRow) * sizeof(rows[0]));
    return {rows, place.count + own};
}
static_assert(kKeptOwnRow + kKeptMostOwnRows + 3 * kMostCopies <= kKeptPlaceRows);
} // namespace

KeptPass::KeptPass(DrawContext* context, const RenderGraphInstance* graph, int32_t pass)
    : m_context(context), m_graph(graph), m_isFur(pass == kFurPass), m_isOnlyForRays(pass == kBlendColourPass)
{
    DeviceImpl& device = ImplOf(context->device);
    device.drawsGlow = m_isOnlyForRays;
    if (!KeepsModels() || !device.list || (m_isOnlyForRays && device.rayNotes == RayNotes::None))
        return;
    m_device = &device;
    m_frame = KeptFrame();
    Items::OfThread().BeginFrame(m_frame);
    DrawnItems().clear();
    for (uint32_t i = 0; i < kFirstSharedSlot; ++i)
    {
        const uint32_t (&words)[kFetchWords] = device.fetchConstants[i];
        m_samplers = Mix(m_samplers, uint64_t{words[0] & ~kAddressBits} << 32 | words[3]);
        m_samplers = Mix(m_samplers, uint64_t{words[4] & ~kLevelBits} << 32 | words[5]);
        m_samplers = Mix(m_samplers, device.lastLevels[i]);
    }
    if (const StreamState& bones = device.streams[kBoneStream]; bones.buffer.data)
        m_bones = device.list->arena.New(bones);
}

KeptPass::~KeptPass()
{
    ImplOf(m_context->device).drawsGlow = false;
}

void KeptPass::ForgetPlaces()
{
    ++ThreadPlaces().serial;
}

// The model with the textures, samplers and values that the item has now. Null when it can't be one.
KeptModel* KeptPass::Choose(KeptItem& kept)
{
    if (kept.isSteady && kept.chosen && kept.chosenFrame == m_frame && kept.chosenSamplers == m_samplers)
        return kept.chosen;

    BoundRead reads[kMaterialReads];
    const uint32_t readCount = kept.material ? kept.material->readCount : 0;
    uint64_t key = Mix(kept.material ? m_samplers : 0, kept.bringsMaterial);
    for (uint32_t i = 0; i < readCount; ++i)
    {
        reads[i] = StateOf(kept, i, *m_graph, *m_device, m_isFur);
        const D3DTexture* const texture = reads[i].texture;
        const bool isLive = texture && texture->d3dFormat;
        if (isLive && texture->kind != D3DTexture::Kind::Cube)
            return nullptr;
        const uint32_t (&words)[kFetchWords] = reads[i].words;
        key = Mix(key, !texture ? 0 : isLive ? uint64_t{Caff_Address(texture->data)} << 1 | 1 : uint64_t{texture->revision} << 1);
        key = Mix(key, uint64_t{words[0]} << 32 | words[3]);
        key = Mix(key, uint64_t{words[4]} << 32 | words[5]);
    }
    thread_local MaterialRegisters registers;
    if (kept.material && !kept.bringsMaterial)
        ReadRegisters(kept, Caff_Address(m_graph->graphData), ConstantsOf(*m_device, kPixelConstants), registers);
    for (size_t i = 0; !kept.bringsMaterial && i < kept.values.size(); ++i)
    {
        uint64_t halves[2];
        std::memcpy(halves, registers[kept.values[i].reg], sizeof(halves));
        key = Mix(Mix(key, halves[0]), halves[1]);
    }

    auto found = std::find_if(kept.variants.begin(), kept.variants.end(),
                              [&](const Variant& variant) { return variant.key == key; });
    if (found == kept.variants.end())
    {
        if (!kept.values.empty() && !kept.bringsMaterial && ++kept.valueVariants > kMostValueVariants)
        {
            Items::OfThread().RetireAll(kept);
            kept.bringsMaterial = true;
            return Choose(kept);
        }
        std::erase_if(kept.variants,
                      [&](const Variant& variant)
                      {
                          const bool isOld = m_frame - variant.frame > kKeptFrames;
                          if (isOld)
                              Items::OfThread().Retire(variant.model);
                          return isOld;
                      });
        if (kept.variants.size() >= kMostVariants)
            return nullptr;
        kept.variants.push_back({key, MakeModel(kept, std::span(reads, readCount), registers), m_frame});
        found = std::prev(kept.variants.end());
    }
    found->frame = m_frame;
    kept.chosen = found->model;
    kept.chosenFrame = m_frame;
    kept.chosenSamplers = m_samplers;
    return kept.chosen;
}

// The material's values, for a model that has none of its own.
void KeptPass::AddMaterial(const KeptItem& kept, KeptDraw* draw)
{
    thread_local MaterialRegisters registers;
    ReadRegisters(kept, Caff_Address(m_graph->graphData), ConstantsOf(*m_device, kPixelConstants), registers);
    auto* const material = static_cast<MaterialConstants*>(m_device->list->arena.Allocate(
        offsetof(MaterialConstants, layers) + kept.material->layerCount * sizeof(MaterialLayerConstants)));
    draw->materialBytes = WorkOutMaterial(*kept.material, registers, material);
    draw->material = material;
    draw->materialFrom = kept.material;
}

// Whether what the pass drew the last time covers all of the copies from the first matrix on.
bool KeptPass::IsHidden(const KeptItem& kept, uint32_t first, uint32_t copies) const
{
    constexpr uint32_t kDepthTest = 2;
    constexpr uint32_t kDepthFunc = 7u << 4;
    constexpr uint32_t kAlways = 7u << 4;
    constexpr uint32_t kDepthBiasEnable = 3u << 11;
    if (!(m_device->depthStencil & kDepthTest) || (m_device->depthStencil & kDepthFunc) == kAlways ||
        (m_device->rasterMode & kDepthBiasEnable))
        return false;
    for (uint32_t i = first; i < first + copies; ++i)
    {
        const Matrix44& matrix = m_context->matrices[i];
        const Matrix44 toScreen = Matrix44_Multiply(
            m_context->batchesMatrices ? Matrix44_Transpose(matrix) : matrix, m_context->viewProjection);
        if (!m_context->occlusion->Hides(*kept.mesh, toScreen, m_device->motion))
            return false;
    }
    return true;
}

// What the copies from the first matrix on hide of others, when they're solid all over.
void KeptPass::NoteOccluder(const KeptItem& kept, uint32_t first, uint32_t copies)
{
    constexpr uint32_t kDepthTestAndWrite = 6;
    constexpr uint32_t kAlphaTestAndMask = 0x18;
    constexpr uint32_t kAlphaBlend = 1u << 31;
    constexpr uint32_t kCullsFronts = 1;
    constexpr uint32_t kCullsBacks = 2;
    constexpr uint32_t kFrontIsClockwise = 4;
    if (!kept.pixel || kept.material->drop.count || (m_device->alphaTest & kAlphaTestAndMask) ||
        (m_device->blendEnable & kAlphaBlend) || (m_device->depthStencil & kDepthTestAndWrite) != kDepthTestAndWrite)
        return;
    const uint32_t mode = m_device->rasterMode;
    const bool showsFronts = !(mode & kCullsFronts);
    const bool showsBacks = (mode & kCullsFronts) || !(mode & kCullsBacks);
    const bool isClockwise = (mode & kFrontIsClockwise) != 0;
    for (uint32_t i = first; i < first + copies; ++i)
    {
        const Matrix44& matrix = m_context->matrices[i];
        m_context->occluders->push_back({kept.mesh,
                                         m_context->batchesMatrices ? Matrix44_Transpose(matrix) : matrix,
                                         isClockwise ? showsFronts : showsBacks, isClockwise ? showsBacks : showsFronts});
    }
}

// Notes down what's solid, or solid in parts, and what's blended over that.
void KeptPass::NoteForRays(const KeptDraw& draw, uint32_t copies, bool castsShadow)
{
    constexpr uint32_t kDepthTest = 2;
    constexpr uint32_t kDepthTestAndWrite = 6;
    const RenderStates states{.alphaTest = m_device->alphaTest, .rasterMode = m_device->rasterMode,
                              .blendModes = m_device->blendModes, .blendEnable = m_device->blendEnable};
    const bool isSky = m_device->rayMask == kRayMaskSky;
    const bool isSeeThrough = IsBlended(states);
    if (m_isFur || !draw.model->pixel || (isSeeThrough && isSky))
        return;
    const uint32_t needed = isSeeThrough ? kDepthTest : isSky ? 0 : kDepthTestAndWrite;
    if ((m_device->depthStencil & needed) != needed)
        return;
    const float reference = isSeeThrough                            ? SeeThroughOf(states)
                            : AlphaFuncOf(states) != kAlphaAlways ? std::max(m_device->alphaReference, 0.004f)
                            : IsCoveredByAlpha(states)            ? 0.5f
                                                                  : 0.0f;
    if (isSeeThrough && reference == 0.0f)
        return;
    const uint8_t mask = isSeeThrough  ? kRayMaskSeeThrough
                         : castsShadow ? m_device->rayMask
                                       : static_cast<uint8_t>(m_device->rayMask & ~kRayMaskCaster);
    if (!mask)
        return;
    const RaySurface* surface = draw.model->raySurface.get();
    if (!surface)
    {
        auto* const own = static_cast<RaySurface*>(m_device->list->arena.Allocate(sizeof(RaySurface)));
        *own = WorkOutRaySurface(draw.model->vertexData, draw.materialFrom, draw.material, draw.model->Averages());
        surface = own;
    }
    m_device->list->rays.push_back({draw.model, draw.place, copies, draw.indexCount / std::max(copies, 1u), draw.bones,
                                    surface, reference, mask, CullOf(states)});
}

bool KeptPass::Draw(const RenderGraphDrawItem& item)
{
    if (!m_device)
        return false;
    DrawnItems().push_back(&item);
    KeptItem& kept = Items::OfThread().Get(Caff_Address(&item));
    if (kept.frame != m_frame)
        Look(kept, item, *m_graph, m_frame);
    // An item without a pixel shader keeps the device's.
    KeptModel* const model = kept.isKept && (item.pixelShader || !m_device->pixelShader) ? Choose(kept) : nullptr;
    const bool isOnlyForRays = m_isOnlyForRays || kept.isOnlyForRays;
    if (!model || isOnlyForRays)
        m_isSame = false;
    if (!model || (isOnlyForRays && m_device->rayNotes == RayNotes::None))
        return false;

    // These have to be the same as in DrawContext_DrawIndexBuffer.
    const uint32_t indexCount = CaffAt<const uint32_t>(item.indexBuffer)[1];
    if (!isOnlyForRays)
    {
        m_context->indicesDrawn += static_cast<uint32_t>(m_context->matrixCount) * indexCount;
        m_context->drawCallCount +=
            static_cast<uint32_t>(m_context->fullDrawCount + (m_context->leftoverMatrices > 0 ? 1 : 0));
    }

    Arena& arena = m_device->list->arena;
    KeptDraw common{};
    common.model = model;
    common.bones = kept.vertexData.data.bones != kNoModelNumber ? m_bones : nullptr;
    if (kept.bringsMaterial)
        AddMaterial(kept, &common);
    if (Places& places = ThreadPlaces(); std::exchange(places.motion, m_device->motion) != m_device->motion)
        ForgetPlaces();
    if (m_context->occlusion && !kept.knowsMesh)
        kept.mesh = ModelMesh_Find(*model, indexCount, &kept.knowsMesh);
    const uint32_t indicesThere = model->indices.size / std::max(model->indices.indexSize, 1u);
    const auto draw = [&](uint32_t first, uint32_t copies)
    {
        common.indexCount = std::min(indexCount * std::max(copies, 1u), indicesThere);
        if (!common.indexCount)
            return;
        const bool hasMesh = m_context->occlusion && kept.mesh && !isOnlyForRays;
        const bool isHidden = hasMesh && IsHidden(kept, first, std::max(copies, 1u));
        if (isHidden && m_device->rayNotes == RayNotes::None)
            return;
        KeptPlace place = FindPlace(*m_context, arena, first, copies);
        if (!kept.own.empty())
            place = AddOwnRows(place, kept, Caff_Address(m_graph->graphData), ConstantsOf(*m_device, kVertexConstants),
                               arena);
        common.place = place.rows;
        common.placeRows = place.count;
        if (m_device->rayNotes != RayNotes::None)
        {
            if (!kept.castsShadow)
                kept.castsShadow = CastsShadow(item, *m_graph, common.bones != nullptr);
            NoteForRays(common, copies, *kept.castsShadow);
        }
        if (isHidden || isOnlyForRays || m_device->rayNotes == RayNotes::Unseen)
            return;
        AddKeptDraw(*m_device, model->pixel != nullptr, model->readsShadows, m_isSame) = common;
        m_isSame = true;
        if (hasMesh && m_context->occluders)
            NoteOccluder(kept, first, std::max(copies, 1u));
    };
    const auto perDraw = static_cast<uint32_t>(m_context->matricesPerDraw);
    const auto fullDraws = static_cast<uint32_t>(m_context->fullDrawCount);
    for (uint32_t i = 0; i < fullDraws; ++i)
        draw(m_context->batchesMatrices ? i * perDraw : i, m_context->batchesMatrices ? perDraw : 0);
    if (m_context->batchesMatrices && m_context->leftoverMatrices > 0)
        draw(fullDraws * perDraw, static_cast<uint32_t>(m_context->leftoverMatrices));
    return !isOnlyForRays;
}
