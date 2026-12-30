#include "render/kept_models.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

#include "platform/window.h"
#include "render/formats.h"
#include "render/quality.h"
#include "render/render_states.h"

namespace render
{
namespace
{
constexpr uint64_t kLookAges = 32; // a model in use has what it's made from looked at this often, so that none of it goes
constexpr uint64_t kIdleAges = 2; // one that wasn't used for so long isn't in the frame that's being put together
constexpr size_t kSweptAtOnce = 256; // of the models with each age, as what they had is only free again a while later
constexpr uint64_t kUnusedAges = 600;
constexpr uint64_t kCrowdedAges = 90; // the same while there are many
constexpr size_t kCrowd = kMostModels / 4 * 3;

// The registers of shaders/model.hlsl's cube and volume textures; flat ones start at 0.
constexpr uint32_t kFirstMaterialCube = 16;
constexpr uint32_t kFirstMaterialVolume = 32;

std::atomic<bool> g_keepsModels{false};
std::atomic<uint64_t> g_frame{0};

const SamplerFetch* FindSampler(std::span<const SamplerFetch> samplers, uint32_t constant)
{
    const auto found = std::find_if(samplers.begin(), samplers.end(),
                                    [&](const SamplerFetch& sampler) { return sampler.use.constant == constant; });
    return found == samplers.end() ? nullptr : &*found;
}
} // namespace

TextureUse TextureUseOf(const MaterialReadData& read, uint8_t n)
{
    const bool cube = read.kind == MaterialReadKind::Cube;
    const bool volume = read.kind == MaterialReadKind::Volume;
    const uint32_t first = cube ? kFirstMaterialCube : volume ? kFirstMaterialVolume : 0;
    return {static_cast<uint8_t>(first + n), read.constant,
            cube     ? ViewKind::Cube
            : volume ? ViewKind::Array
                     : ViewKind::Flat};
}

bool KeepsModels()
{
    return g_keepsModels.load(std::memory_order_relaxed);
}

void SetKeepsModels(bool backendCan)
{
    g_keepsModels = backendCan && !platform::HasArgument("-oldmodels");
}

uint64_t KeptFrame()
{
    return g_frame.load(std::memory_order_relaxed);
}

void CountKeptFrame()
{
    ++g_frame;
}

void AddTextures(TextureCache& cache, std::span<const TextureFetch> textures, std::span<const SamplerFetch> samplers,
                 Stage stage, bool isKept, std::span<uint32_t> stacks, std::vector<TextureBinding>* textureBindings,
                 std::vector<SamplerBinding>* samplerBindings)
{
    struct Seen
    {
        uint32_t levels; // from the binding's first on, or 0 for all
        bool volume;
    };
    Seen seen[kFetchConstants] = {};
    for (const TextureFetch& fetched : textures)
    {
        const TextureUse& use = fetched.use;
        const D3DTexture& texture = fetched.texture;
        TextureBinding binding{stage, use.view, use.slot, 0, TextureId::None};
        if (const TextureCache::Image image = cache.Find(texture, use.view, isKept); image.texture != TextureId::None)
        {
            const uint32_t last = image.firstLevel + image.levels - 1;
            LevelRange levels{image.firstLevel, last};
            const SamplerFetch* const sampler = FindSampler(samplers, use.constant);
            if (sampler)
                levels = LevelsOf(sampler->fetch, image.firstLevel, image.levels);
            binding.texture = image.texture;
            binding.firstLevel = static_cast<uint8_t>(levels.first - image.firstLevel);
            if (use.constant < kFetchConstants)
                seen[use.constant] = {levels.last == last ? 0 : levels.last - levels.first + 1,
                                      use.view == ViewKind::Volume};
            binding.components = PackComponents(texture.components[0], texture.components[1], texture.components[2],
                                                texture.components[3]);
            if (fetched.place < stacks.size() && sampler && use.view == ViewKind::Array)
                stacks[fetched.place] = StackBits(sampler->fetch, sampler->use);
        }
        textureBindings->push_back(binding);
    }
    for (const auto& [use, fetch] : samplers)
    {
        const Seen used = use.constant < kFetchConstants ? seen[use.constant] : Seen{};
        samplerBindings->push_back({stage, use.slot, SamplerOf(fetch, use, used.volume, used.levels)});
    }
}

// It changes when something may have gone that models are made from, and every kLookAges, at another time for each model.
uint32_t ModelObjects::StampFor(const KeptModel& model) const
{
    return static_cast<uint32_t>(1 + (m_age + model.turn) / kLookAges + m_textures.Drops() + m_geometry.Drops() +
                                 m_samplerChanges);
}

ModelId ModelObjects::Get(KeptModel& model)
{
    const uint32_t stamp = StampFor(model);
    // Before made is read, so that DestroyUnused either sees it or has taken that away already.
    if (model.usedAt.load(std::memory_order_relaxed) != m_age)
        model.usedAt.store(m_age);
    const uint64_t made = model.made.load();
    if (made >> 32 != stamp)
        return Look(model, stamp);
    for (uint32_t i = 0; model.hasLive && i < model.readCount; ++i) // which brings them up to date
        m_textures.Find(model.textures[i].texture, model.textures[i].use.view);
    return static_cast<ModelId>(static_cast<uint32_t>(made));
}

ModelId ModelObjects::Look(KeptModel& model, uint32_t stamp)
{
    thread_local std::vector<TextureBinding> textures; // kept for their memory
    thread_local std::vector<SamplerBinding> samplers;
    const uint32_t anisotropy = m_anisotropy;
    textures.clear();
    samplers.clear();
    uint32_t stacks[kMaterialReads] = {};
    AddTextures(m_textures, std::span(model.textures.get(), model.readCount),
                std::span(model.samplers.get(), model.readCount), Stage::Pixel, true, stacks, &textures, &samplers);
    const BufferSlice buffers[2] = {
        m_geometry.Keep({model.vertices.data, model.vertices.size, model.vertices.revision}),
        m_geometry.Keep({model.indices.data, model.indices.size, model.indices.revision})};
    if (buffers[0].buffer == BufferId::None || buffers[1].buffer == BufferId::None)
        return ModelId::None;
    ShaderId pixel[2] = {};
    if (model.pixel)
    {
        pixel[0] = m_shaders.Get(*model.pixel);
        pixel[1] = m_shaders.Get(*model.pixel, true);
        if (pixel[0] == ShaderId::None || pixel[1] == ShaderId::None)
            return ModelId::None;
    }

    const std::lock_guard lock(m_sharing.mutex);
    const uint64_t before = model.made.load(std::memory_order_relaxed);
    auto id = static_cast<ModelId>(static_cast<uint32_t>(before));
    if (before >> 32 == stamp) // another thread was faster
        return id;
    bool isSame = id != ModelId::None && model.madeAnisotropy == anisotropy &&
                  std::equal(std::begin(buffers), std::end(buffers), model.madeBuffers);
    for (uint32_t i = 0; isSame && i < model.readCount; ++i)
        isSame = textures[i].texture == model.madeTextures[i];
    if (!isSame)
    {
        if (id != ModelId::None)
            m_backend.DestroyModel(id);
        else if (!MakeRoom())
            return ModelId::None;
        std::copy(std::begin(buffers), std::end(buffers), model.madeBuffers);
        model.madeAnisotropy = anisotropy;
        for (uint32_t i = 0; i < model.readCount; ++i)
            model.madeTextures[i] = textures[i].texture;
        std::copy(std::begin(stacks), std::end(stacks), model.stacks);
        model.hasStacks = std::any_of(std::begin(stacks), std::end(stacks), [](uint32_t bits) { return bits != 0; });
        id = Make(model, textures, samplers, pixel);
    }
    if (id != ModelId::None && !model.isListed)
    {
        model.isListed = true;
        model.turn = m_turns++ % kLookAges;
        stamp = StampFor(model);
        m_all.push_back(&model);
    }
    // What's left out now to save time is looked for again with the next draw.
    const uint64_t valid = m_allowance.IsLimited() || id == ModelId::None ? 0 : stamp;
    model.made.store(valid << 32 | static_cast<uint32_t>(id), std::memory_order_release);
    return id;
}

ModelId ModelObjects::Make(const KeptModel& model, std::span<const TextureBinding> textures,
                           std::span<const SamplerBinding> samplers, const ShaderId (&pixel)[2])
{
    ModelDesc desc{};
    desc.vertices = model.madeBuffers[0];
    desc.indices = model.madeBuffers[1];
    desc.indexSize = model.indices.indexSize;
    std::copy(std::begin(pixel), std::end(pixel), desc.pixel);
    desc.hasGeneral = model.pixel && model.pixel->general;
    desc.vertexConstants = std::as_bytes(std::span(&model.vertexData, 1));
    desc.pixelConstants = std::span<const std::byte>(model.material.get(), model.materialBytes);
    desc.textures = textures;
    desc.samplers = samplers;
    return m_backend.CreateModel(desc);
}

void ModelObjects::Destroy(KeptModel& model)
{
    m_backend.DestroyModel(static_cast<ModelId>(static_cast<uint32_t>(model.made.exchange(0))));
    model.isListed = false;
}

void ModelObjects::Drop(std::span<KeptModel* const> models)
{
    bool wasListed = false;
    for (KeptModel* const model : models)
    {
        if (!model->isListed)
            continue;
        Destroy(*model);
        wasListed = true;
    }
    if (wasListed)
        std::erase_if(m_all, [](const KeptModel* model) { return !model->isListed; });
    for (const KeptModel* const model : models)
        delete model;
}

bool ModelObjects::DestroyUnused(KeptModel& model, uint64_t ages)
{
    if (m_age - model.usedAt.load() < ages)
        return false;
    const uint64_t made = model.made.exchange(0);
    if (m_age - model.usedAt.load() < ages) // another thread has just asked for it
    {
        model.made.store(made);
        return false;
    }
    m_backend.DestroyModel(static_cast<ModelId>(static_cast<uint32_t>(made)));
    model.isListed = false;
    return true;
}

bool ModelObjects::SweepNext(uint64_t ages)
{
    if (m_swept >= m_all.size())
        m_swept = 0;
    KeptModel*& model = m_all[m_swept];
    if (!DestroyUnused(*model, ages))
    {
        ++m_swept;
        return false;
    }
    model = m_all.back();
    m_all.pop_back();
    return true;
}

// A world that fades in makes new models with each picture, so there can be thousands that are over with already.
bool ModelObjects::MakeRoom()
{
    if (m_all.size() < kMostModels)
        return true;
    if (m_fullAge == m_age)
        return false;
    for (size_t left = m_all.size(); left; --left)
    {
        if (SweepNext(kIdleAges))
            return true;
    }
    m_fullAge = m_age;
    return false;
}

void ModelObjects::EndFrame(bool ages)
{
    const uint32_t anisotropy = g_leastAnisotropy;
    if (std::exchange(m_anisotropy, anisotropy) != anisotropy)
        ++m_samplerChanges;
    if (!ages)
        return;
    ++m_age;
    const uint64_t most = m_all.size() > kCrowd ? kCrowdedAges : kUnusedAges;
    for (size_t left = std::min(kSweptAtOnce, m_all.size()); left; --left)
        SweepNext(most);
}

void ModelObjects::DropUnused()
{
    std::erase_if(m_all, [&](KeptModel* model) { return DestroyUnused(*model, kIdleAges); });
}
} // namespace render
