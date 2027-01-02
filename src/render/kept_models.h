#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "assets/d3d_buffer.h"
#include "render/backend.h"
#include "render/copy_allowance.h"
#include "render/draw_state.h"
#include "render/geometry_cache.h"
#include "render/material.h"
#include "render/model_vertex.h"
#include "render/shader_library.h"
#include "render/sharing.h"
#include "render/shine.h"
#include "render/texture_average.h"
#include "render/texture_cache.h"

// Parts of models that the graphics card keeps with all they're drawn with, so that a draw only says which it is and
// where. src/game/kept_draws.cpp makes them from the game's draw items.
namespace render
{
constexpr uint32_t kKeptFixedConstants = 16;
constexpr uint32_t kKeptPlaceRows = 160;
constexpr uint32_t kKeptScreenRow = 3; // the rows to the world come first
constexpr uint32_t kKeptBatchRow = 7;
constexpr uint32_t kKeptMotionRow = 8;
constexpr uint32_t kKeptOwnRow = 12;
constexpr uint32_t kKeptMostOwnRows = 24;
constexpr uint32_t kKeptMostInRow = 64; // draws of one command

// What a KeptVertexData's push and places have in place of a register's number.
constexpr uint32_t kKeptFixedNumber = 0x100;  // and which of the fixed constants it is
constexpr uint32_t kKeptMovingNumber = 0x200; // and which of the place's rows

// b2 of shaders/model_vertex_kept.hlsl.
struct KeptVertexData
{
    ModelVertexData data;
    float fixedConstants[kKeptFixedConstants][4];
};
static_assert(sizeof(KeptVertexData) % 16 == 0 && sizeof(KeptVertexData) <= kMostVertexModelConstants);
static_assert(sizeof(MaterialConstants) <= kMostPixelModelConstants);

// It stays as it is once it's drawn, but for what ModelObjects has at its end. A world has thousands, so what differs in
// size from one to the next is only as big as it has to be.
struct KeptModel
{
    KeptVertexData vertexData;
    D3DVertexBuffer vertices; // both buffers have a revision
    D3DIndexBuffer indices;
    const Program* pixel;   // null when it draws no colours
    bool readsShadows;
    bool isShiny;           // WorkOutShine's; false when each draw brings its own material
    bool hasLive;           // textures that the GPU can draw to
    uint32_t materialBytes; // 0 when each draw brings its own
    std::unique_ptr<std::byte[]> material; // so much of a MaterialConstants
    std::unique_ptr<std::byte[]> bareMaterial; // the same after DropSurroundings, when it's shiny and had any
    std::unique_ptr<const ShineMaterial> shine; // when it's shiny
    std::unique_ptr<const RaySurface> raySurface; // null when each draw brings its own material, or nothing traces rays
    std::unique_ptr<TextureAverage[]> averages; // of each read, when each draw brings its own material for rays too
    uint32_t readCount;
    std::unique_ptr<TextureFetch[]> textures; // one for each read, as are the samplers
    std::unique_ptr<SamplerFetch[]> samplers;

    std::atomic<uint64_t> made{0}; // the backend's model, and above its 32 bits when what it's made from was looked at
    std::atomic<uint64_t> usedAt{0}; // the age it was last asked for in
    uint32_t turn = 0;
    bool isListed = false;
    BufferSlice madeBuffers[2] = {};
    uint32_t madeAnisotropy = 0; // g_leastAnisotropy
    TextureId madeTextures[kMaterialReads] = {};
    uint32_t stacks[kMaterialReads] = {}; // for PixelDrawConstants, and whether there are any
    bool hasStacks = false;

    std::span<const TextureAverage> Averages() const { return {averages.get(), averages ? readCount : 0}; }
};

struct KeptDraw
{
    KeptModel* model;
    const float (*place)[4]; // draws with the same one share it
    uint32_t placeRows;
    uint32_t indexCount;
    const StreamState* bones;          // or null
    const MaterialConstants* material; // when the model has none
    uint32_t materialBytes;
    const MaterialData* materialFrom;
};

// The texture that a material's n-th read has.
TextureUse TextureUseOf(const MaterialReadData& read, uint8_t n);

// Whether there's a backend that can keep models, and -oldmodels doesn't have them drawn as they were.
bool KeepsModels();
void SetKeepsModels(bool backendCan);

// Counts the swaps. What was recorded this many before is over with.
uint64_t KeptFrame();
void CountKeptFrame();
constexpr uint64_t kKeptFrames = 300;

// Deletes models that no command recorded in the last kKeptFrames draws. In renderer.cpp.
void DropModels(std::vector<KeptModel*> models);

// Adds what a stage's textures and samplers are for a draw, and by the textures' places the StackBits of stacks.
// isKept is TextureCache::Find's.
void AddTextures(TextureCache& cache, std::span<const TextureFetch> textures, std::span<const SamplerFetch> samplers,
                 Stage stage, bool isKept, std::span<uint32_t> stacks, std::vector<TextureBinding>* textureBindings,
                 std::vector<SamplerBinding>* samplerBindings);

// The backend's models for them, made when they're first drawn. Several threads can ask for them at once while the caches
// are shared.
class ModelObjects
{
public:
    ModelObjects(Backend& backend, Sharing& sharing, const CopyAllowance& allowance, ShaderObjects& shaders,
                 TextureCache& textures, GeometryCache& geometry)
        : m_backend(backend), m_sharing(sharing), m_allowance(allowance), m_shaders(shaders), m_textures(textures),
          m_geometry(geometry)
    {
    }

    ModelId Get(KeptModel& model); // None when it can't be made
    void Drop(std::span<KeptModel* const> models);
    void EndFrame(bool ages); // what isn't used gets older only when ages is set
    void DropUnused();        // all that aren't in use, such as those of the world before

private:
    uint32_t StampFor(const KeptModel& model) const;
    ModelId Look(KeptModel& model, uint32_t stamp);
    ModelId Make(const KeptModel& model, std::span<const TextureBinding> textures,
                 std::span<const SamplerBinding> samplers, const ShaderId (&pixel)[2]);
    void Destroy(KeptModel& model);
    bool DestroyUnused(KeptModel& model, uint64_t ages); // false when it was used in the last so many
    bool SweepNext(uint64_t ages); // the same with the next in m_all, which goes out of it, or goes on to the one after
    bool MakeRoom();               // for one more; false when all there can be are in use

    Backend& m_backend;
    Sharing& m_sharing;
    const CopyAllowance& m_allowance;
    ShaderObjects& m_shaders;
    TextureCache& m_textures;
    GeometryCache& m_geometry;
    std::vector<KeptModel*> m_all; // that have one of the backend's
    size_t m_swept = 0;            // where in them SweepNext goes on
    uint64_t m_fullAge = 0;        // the last in which MakeRoom found none to destroy
    uint32_t m_turns = 0;
    uint32_t m_anisotropy = 0;     // g_leastAnisotropy as of this frame, and how often it has changed
    uint32_t m_samplerChanges = 0;
    uint64_t m_age = 1;
};
} // namespace render
