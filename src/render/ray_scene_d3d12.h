#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <tuple>
#include <vector>

#include "render/backend.h"
#include "render/free_ranges.h"

// Direct3D 12's trees of the scene's triangles, which rays are traced through. The backend has the memory of what they're
// made from, and records what comes of each Finish.
namespace render
{
// A part of a model as the graphics card has it.
struct RayMeshSource
{
    D3D12_GPU_VIRTUAL_ADDRESS vertices;
    D3D12_GPU_VIRTUAL_ADDRESS indices;
    uint32_t vertexBytes;
    uint32_t stride;
    uint32_t wholeFloats;
    uint32_t indexSize;
    uint32_t count;  // of indices
    uint32_t copies; // of each vertex that the indices mean
};

struct RayBones
{
    D3D12_GPU_VIRTUAL_ADDRESS matrices; // 0 without any
    uint32_t numbers;
    uint32_t weights;
};

// The tree of a mesh that keeps its shape.
struct RayTree;

// A run of shaders/ray_vertices.hlsl.
struct RayDispatch
{
    ID3D12PipelineState* pipeline;
    D3D12_GPU_VIRTUAL_ADDRESS source;
    D3D12_GPU_VIRTUAL_ADDRESS bones;
    uint32_t constants[6];
    uint32_t groups;
};

struct RayBuild
{
    D3D12_RAYTRACING_GEOMETRY_DESC geometry;
    D3D12_GPU_VIRTUAL_ADDRESS to;
    D3D12_GPU_VIRTUAL_ADDRESS scratch;
    bool isChanging;         // every frame, so it's quick to build instead of to trace
    bool hasVerticesInWork;  // what the dispatches made
    bool hasIndicesInWork;
};

class RaySceneD3D12
{
public:
    static constexpr uint32_t kConstants = 6;
    enum RootParameter : UINT
    {
        kRootConstants,
        kRootSource,
        kRootBones,
        kRootResults,
    };

    // retire is given what the graphics card may still use.
    using Retire = std::function<void(Microsoft::WRL::ComPtr<ID3D12Pageable> object)>;

    bool Start(ID3D12Device* device, Retire retire); // false when the graphics card can't trace rays from any shader

    void Begin(uint64_t finished, size_t count); // the fence's value, and how many instances there are at most
    // The mesh's tree is kept in tree. A new one may have to wait for a later frame, and its surface is all zeros then.
    void Add(uint32_t number, const RayInstance& instance, const RayMeshSource& mesh, const RayBones& bones,
             uint32_t table, std::span<const RayPlace> places, std::shared_ptr<RayTree>* tree);

    // What's needed of memory the shaders write to, then what comes of it. inUse is the fence that the frame ends with.
    uint64_t WorkBytes() const { return m_work; }
    uint64_t ScratchBytes();
    bool Finish(D3D12_GPU_VIRTUAL_ADDRESS work, D3D12_GPU_VIRTUAL_ADDRESS scratch, uint64_t inUse);

    std::span<const D3D12_RAYTRACING_INSTANCE_DESC> Places() const { return m_places; }
    std::span<const RaySurface> Surfaces() const { return m_surfaces; }
    std::span<const RayDispatch> Dispatches() const { return m_dispatches; }
    std::span<const RayBuild> Builds() const { return m_builds; }
    ID3D12RootSignature* Signature() const { return m_signature.Get(); }
    D3D12_GPU_VIRTUAL_ADDRESS Address() const { return m_address; } // of the scene's tree

    static D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS InputsOf(const RayBuild& build);
    static D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS InputsOf(D3D12_GPU_VIRTUAL_ADDRESS places,
                                                                         uint32_t count);

private:
    struct Block
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        D3D12_GPU_VIRTUAL_ADDRESS address;
        FreeRanges free;
    };
    struct Grave
    {
        uint64_t fence;
        Block* block;
        uint64_t offset;
        uint64_t size;
    };
    using Key = std::tuple<D3D12_GPU_VIRTUAL_ADDRESS, D3D12_GPU_VIRTUAL_ADDRESS, uint32_t, uint32_t>;
    friend struct RayTree;

    bool MakePipelines();
    Microsoft::WRL::ComPtr<ID3D12Resource> MakeMemory(uint64_t size);
    std::shared_ptr<RayTree> MakeTree(const Key& key, const RayMeshSource& mesh);
    uint64_t Bend(const RayMeshSource& mesh, const RayBones& bones); // where the positions will be
    void AddBuild(RayBuild build, uint64_t* size);
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO
    SizesOf(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs) const;

    Microsoft::WRL::ComPtr<ID3D12Device5> m_device;
    Retire m_retire;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_signature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_bend;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_divide;

    std::vector<std::unique_ptr<Block>> m_blocks;
    std::map<Key, std::shared_ptr<RayTree>> m_trees;
    std::deque<Grave> m_graves;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_changing; // the trees of what's bent, then the scene's
    uint64_t m_changingSize = 0;
    D3D12_GPU_VIRTUAL_ADDRESS m_address = 0;

    // Of this frame. Until Finish, addresses of the changing trees and of work are only offsets.
    std::vector<D3D12_RAYTRACING_INSTANCE_DESC> m_places;
    std::vector<uint32_t> m_bentPlaces; // which of those are of changing trees
    std::vector<RaySurface> m_surfaces; // by the instances' numbers
    std::vector<RayDispatch> m_dispatches;
    std::vector<RayBuild> m_builds;
    std::map<std::pair<D3D12_GPU_VIRTUAL_ADDRESS, D3D12_GPU_VIRTUAL_ADDRESS>, uint64_t> m_bent;
    uint64_t m_work = 0;
    uint64_t m_scratch = 0;
    uint64_t m_changed = 0;
    uint64_t m_triangles = 0; // of the new trees
};
} // namespace render
