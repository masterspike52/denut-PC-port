#include "render/ray_scene_d3d12.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string_view>
#include <utility>

#include "render/shader_library.h"

namespace render
{
using Microsoft::WRL::ComPtr;

struct RayTree
{
    RaySceneD3D12& scene;
    RaySceneD3D12::Key key;
    RaySceneD3D12::Block* block;
    uint64_t offset;
    uint64_t size;
    uint64_t used = 0; // the fence of the last frame that has it

    RayTree(RaySceneD3D12& of, const RaySceneD3D12::Key& with, RaySceneD3D12::Block* in, uint64_t at, uint64_t bytes)
        : scene(of), key(with), block(in), offset(at), size(bytes)
    {
    }
    RayTree(const RayTree&) = delete;
    RayTree& operator=(const RayTree&) = delete;

    D3D12_GPU_VIRTUAL_ADDRESS Address() const { return block->address + offset; }
};

namespace
{
constexpr uint64_t kBlockSize = 32ull << 20;
constexpr uint64_t kTreeAlignment = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
constexpr uint64_t kWorkAlignment = 16;
constexpr uint64_t kMostNewTriangles = 400000; // a frame
constexpr uint32_t kGroupSize = 64;            // of shaders/ray_vertices.hlsl
constexpr uint32_t kMostPlaces = 1u << 24;     // that a ray can tell apart

uint64_t AlignUp(uint64_t value, uint64_t alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

// The offset of something that goes behind what's there.
uint64_t Append(uint64_t* size, uint64_t bytes, uint64_t alignment)
{
    const uint64_t offset = AlignUp(*size, alignment);
    *size = offset + bytes;
    return offset;
}

D3D12_RAYTRACING_GEOMETRY_DESC GeometryOf(const RayMeshSource& mesh)
{
    D3D12_RAYTRACING_GEOMETRY_DESC geometry = {};
    geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
    D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC& triangles = geometry.Triangles;
    triangles.IndexBuffer = mesh.indices;
    triangles.IndexCount = mesh.count;
    triangles.IndexFormat = mesh.indexSize == 4 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
    triangles.VertexBuffer = {mesh.vertices, mesh.stride};
    triangles.VertexCount = mesh.vertexBytes / mesh.stride;
    triangles.VertexFormat = mesh.wholeFloats ? DXGI_FORMAT_R32G32B32_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT;
    return geometry;
}

// Whether it turns triangles over, which rays don't see: they go by how a triangle is in its own space.
bool IsMirrored(const RayPlace& place)
{
    const auto& m = place.toWorld;
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
               m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]) <
           0.0f;
}
} // namespace

bool RaySceneD3D12::Start(ID3D12Device* device, Retire retire)
{
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options = {};
    D3D12_FEATURE_DATA_SHADER_MODEL model = {D3D_SHADER_MODEL_6_5};
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&m_device))) ||
        FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options, sizeof(options))) ||
        options.RaytracingTier < D3D12_RAYTRACING_TIER_1_1 ||
        FAILED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) ||
        model.HighestShaderModel < D3D_SHADER_MODEL_6_5 || !MakePipelines())
    {
        m_device.Reset();
        return false;
    }
    m_retire = std::move(retire);
    return true;
}

bool RaySceneD3D12::MakePipelines()
{
    D3D12_ROOT_PARAMETER parameters[4] = {};
    parameters[kRootConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[kRootConstants].Constants.Num32BitValues = kConstants;
    parameters[kRootSource].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[kRootBones].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[kRootBones].Descriptor.ShaderRegister = 1;
    parameters[kRootResults].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC desc = {};
    desc.NumParameters = static_cast<UINT>(std::size(parameters));
    desc.pParameters = parameters;
    ComPtr<ID3DBlob> blob;
    ComPtr<ID3DBlob> errors;
    if (FAILED(::D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &errors)) ||
        FAILED(m_device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_signature))))
        return false;

    const auto make = [&](std::string_view name, ComPtr<ID3D12PipelineState>* to)
    {
        const Program* const program = FindProgram(name);
        const std::span<const uint8_t> code = program ? program->Code(ShaderCode::Dxbc, false) : std::span<const uint8_t>();
        if (code.empty())
            return false;
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline = {};
        pipeline.pRootSignature = m_signature.Get();
        pipeline.CS = {code.data(), code.size()};
        return SUCCEEDED(m_device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&*to)));
    };
    return make("ray_vertices.Bend", &m_bend) && make("ray_vertices.Divide", &m_divide);
}

ComPtr<ID3D12Resource> RaySceneD3D12::MakeMemory(uint64_t size)
{
    D3D12_HEAP_PROPERTIES properties = {};
    properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> resource;
    m_device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc,
                                      D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr,
                                      IID_PPV_ARGS(&resource));
    return resource;
}

D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS RaySceneD3D12::InputsOf(const RayBuild& build)
{
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.Flags = build.isChanging ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD
                                    : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.NumDescs = 1;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = &build.geometry;
    return inputs;
}

D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS RaySceneD3D12::InputsOf(D3D12_GPU_VIRTUAL_ADDRESS places,
                                                                             uint32_t count)
{
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.NumDescs = count;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.InstanceDescs = places;
    return inputs;
}

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO
RaySceneD3D12::SizesOf(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs) const
{
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO sizes = {};
    m_device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &sizes);
    return sizes;
}

void RaySceneD3D12::Begin(uint64_t finished, size_t count)
{
    m_places.clear();
    m_bentPlaces.clear();
    m_surfaces.assign(count, {});
    m_dispatches.clear();
    m_builds.clear();
    m_bent.clear();
    m_work = m_scratch = m_changed = m_triangles = 0;

    // Nothing else has these, so another mesh may be at their addresses by now.
    std::erase_if(m_trees,
                  [&](const auto& entry)
                  {
                      const RayTree& tree = *entry.second;
                      if (entry.second.use_count() > 1)
                          return false;
                      m_graves.push_back({tree.used, tree.block, tree.offset, tree.size});
                      return true;
                  });
    std::erase_if(m_graves,
                  [&](const Grave& grave)
                  {
                      if (grave.fence > finished)
                          return false;
                      grave.block->free.Give(grave.offset, grave.size);
                      return true;
                  });
}

std::shared_ptr<RayTree> RaySceneD3D12::MakeTree(const Key& key, const RayMeshSource& mesh)
{
    const uint64_t triangles = mesh.count / 3;
    if (m_triangles && m_triangles + triangles > kMostNewTriangles)
        return nullptr;
    RayBuild build = {GeometryOf(mesh), 0, 0, false, false, false};
    const bool isDivided = mesh.copies > 1;
    if (isDivided)
        build.geometry.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
    const uint64_t size = AlignUp(SizesOf(InputsOf(build)).ResultDataMaxSizeInBytes, kTreeAlignment);
    if (!size)
        return nullptr;

    Block* block = nullptr;
    uint64_t offset = FreeRanges::kNowhere;
    for (const std::unique_ptr<Block>& each : m_blocks)
    {
        offset = each->free.Take(size, kTreeAlignment);
        block = each.get();
        if (offset != FreeRanges::kNowhere)
            break;
    }
    if (offset == FreeRanges::kNowhere)
    {
        const uint64_t blockSize = std::max(size, kBlockSize);
        ComPtr<ID3D12Resource> memory = MakeMemory(blockSize);
        if (!memory)
            return nullptr;
        const D3D12_GPU_VIRTUAL_ADDRESS address = memory->GetGPUVirtualAddress();
        m_blocks.push_back(std::make_unique<Block>(std::move(memory), address, FreeRanges(blockSize)));
        block = m_blocks.back().get();
        offset = block->free.Take(size, kTreeAlignment);
    }

    if (isDivided)
    {
        const uint64_t at = Append(&m_work, uint64_t{mesh.count} * 4, kWorkAlignment);
        m_dispatches.push_back({m_divide.Get(), mesh.indices, mesh.indices,
                                {mesh.count, static_cast<uint32_t>(at), 0, mesh.indexSize, mesh.copies, 0},
                                (mesh.count + kGroupSize - 1) / kGroupSize});
        build.geometry.Triangles.IndexBuffer = at;
        build.hasIndicesInWork = true;
    }
    build.to = block->address + offset;
    AddBuild(build, nullptr);
    m_triangles += triangles;
    auto tree = std::make_shared<RayTree>(*this, key, block, offset, size);
    m_trees.emplace(key, tree);
    return tree;
}

// With size, the tree is one of the changing ones and goes behind those that are there.
void RaySceneD3D12::AddBuild(RayBuild build, uint64_t* size)
{
    const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO sizes = SizesOf(InputsOf(build));
    build.scratch = Append(&m_scratch, sizes.ScratchDataSizeInBytes, kTreeAlignment);
    if (size)
        build.to = Append(size, sizes.ResultDataMaxSizeInBytes, kTreeAlignment);
    m_builds.push_back(build);
}

uint64_t RaySceneD3D12::Bend(const RayMeshSource& mesh, const RayBones& bones)
{
    const auto [known, isNew] = m_bent.try_emplace({mesh.vertices, bones.matrices}, 0);
    if (!isNew)
        return known->second;
    const uint32_t count = mesh.vertexBytes / mesh.stride;
    known->second = Append(&m_work, uint64_t{count} * 12, kWorkAlignment);
    m_dispatches.push_back({m_bend.Get(), mesh.vertices, bones.matrices,
                            {count, static_cast<uint32_t>(known->second), mesh.stride, mesh.wholeFloats, bones.numbers,
                             bones.weights},
                            (count + kGroupSize - 1) / kGroupSize});
    return known->second;
}

void RaySceneD3D12::Add(uint32_t number, const RayInstance& instance, const RayMeshSource& mesh, const RayBones& bones,
                        uint32_t table, std::span<const RayPlace> places, std::shared_ptr<RayTree>* tree)
{
    if (number >= m_surfaces.size() || mesh.count < 3 || !mesh.stride || !mesh.copies ||
        mesh.vertexBytes < mesh.stride || places.empty() || m_places.size() + places.size() > kMostPlaces)
        return;
    RaySurface surface = instance.surface;
    surface.table = table;
    surface.bent = UINT32_MAX;
    surface.indexSize = mesh.indexSize;

    D3D12_GPU_VIRTUAL_ADDRESS address = 0;
    if (bones.matrices)
    {
        if (mesh.copies > 1)
            return;
        const uint64_t positions = Bend(mesh, bones);
        surface.bent = static_cast<uint32_t>(positions);
        RayBuild build = {GeometryOf(mesh), 0, 0, true, true, false};
        build.geometry.Triangles.VertexBuffer = {positions, 12};
        build.geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
        AddBuild(build, &m_changed);
        address = m_builds.back().to;
    }
    else
    {
        const Key key{mesh.vertices, mesh.indices, mesh.count, mesh.copies};
        if (!*tree || (*tree)->key != key)
        {
            const auto known = m_trees.find(key);
            *tree = known != m_trees.end() ? known->second : MakeTree(key, mesh);
        }
        if (!*tree)
            return;
        (*tree)->used = UINT64_MAX; // until Finish knows
        address = (*tree)->Address();
    }

    m_surfaces[number] = surface;
    for (const RayPlace& place : places)
    {
        D3D12_RAYTRACING_INSTANCE_DESC desc = {};
        static_assert(sizeof(desc.Transform) == sizeof(place.toWorld));
        std::memcpy(desc.Transform, place.toWorld, sizeof(desc.Transform));
        desc.InstanceID = number;
        desc.InstanceMask = instance.mask;
        desc.Flags = instance.isOpaque ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE
                                       : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE;
        if (instance.cull == kCullNone)
            desc.Flags |= D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
        else if ((instance.cull == kCullBackFaces) != IsMirrored(place))
            desc.Flags |= D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_FRONT_COUNTERCLOCKWISE;
        desc.AccelerationStructure = address;
        if (bones.matrices)
            m_bentPlaces.push_back(static_cast<uint32_t>(m_places.size()));
        m_places.push_back(desc);
    }
}

uint64_t RaySceneD3D12::ScratchBytes()
{
    return m_scratch + kTreeAlignment + SizesOf(InputsOf(0, static_cast<uint32_t>(m_places.size()))).ScratchDataSizeInBytes;
}

bool RaySceneD3D12::Finish(D3D12_GPU_VIRTUAL_ADDRESS work, D3D12_GPU_VIRTUAL_ADDRESS scratch, uint64_t inUse)
{
    const uint64_t scene =
        Append(&m_changed, SizesOf(InputsOf(0, static_cast<uint32_t>(m_places.size()))).ResultDataMaxSizeInBytes,
               kTreeAlignment);
    if (m_changed > m_changingSize)
    {
        m_retire(std::move(m_changing));
        m_changingSize = AlignUp(m_changed + m_changed / 2, 1ull << 20);
        m_changing = MakeMemory(m_changingSize);
        if (!m_changing)
            m_changingSize = 0;
    }
    if (!m_changing)
    {
        m_address = 0;
        return false;
    }
    const D3D12_GPU_VIRTUAL_ADDRESS changing = m_changing->GetGPUVirtualAddress();
    m_address = changing + scene;
    for (const uint32_t place : m_bentPlaces)
        m_places[place].AccelerationStructure += changing;
    for (RayBuild& build : m_builds)
    {
        build.scratch += scratch;
        if (build.isChanging)
            build.to += changing;
        if (build.hasVerticesInWork)
            build.geometry.Triangles.VertexBuffer.StartAddress += work;
        if (build.hasIndicesInWork)
            build.geometry.Triangles.IndexBuffer += work;
    }
    for (auto& [key, tree] : m_trees)
    {
        if (tree->used == UINT64_MAX)
            tree->used = inUse;
    }
    return true;
}
} // namespace render
