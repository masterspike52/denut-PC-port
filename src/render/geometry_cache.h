#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

#include "assets/d3d_buffer.h"
#include "render/backend.h"
#include "render/copy_allowance.h"
#include "render/draw_state.h"

// The GPU's copies of the game's vertex and index buffers, and the vertices and indices that take the place of what the
// Xbox draws and PCs don't.
namespace render
{
// D3DPRIMITIVETYPEs.
constexpr uint32_t kPointList = 1;
constexpr uint32_t kLineList = 2;
constexpr uint32_t kLineStrip = 3;
constexpr uint32_t kTriangleList = 4;
constexpr uint32_t kTriangleFan = 5;
constexpr uint32_t kTriangleStrip = 6;
constexpr uint32_t kRectangleList = 8;
constexpr uint32_t kQuadList = 13;
constexpr uint32_t kQuadStrip = 14;
constexpr uint32_t kTrianglePatch = 17;
constexpr uint32_t kQuadPatch = 18;

// A resource's memory, as its header says it is.
struct Memory
{
    const uint8_t* data;
    uint32_t size;
    uint32_t revision;
};

// Patches cut into triangles ahead of time, as evenly as the Xbox's tessellator does at one whole level.
struct PatchMesh
{
    BufferId vertices; // the two registers the tessellator gives a vertex shader: three floats, then one
    BufferId indices;  // 32-bit
    uint32_t verticesPerPatch;
    uint32_t indicesPerPatch;
};
constexpr uint32_t kPatchVertexSize = 16;
constexpr uint32_t kPatchSecondOffset = 12;

class GeometryCache
{
public:
    GeometryCache(Backend& backend, CopyAllowance& allowance) : m_backend(backend), m_allowance(allowance)
    {
    }

    // At most size bytes from the offset on; None past the end. Buffers that can change go to the GPU anew each time.
    BufferSlice Slice(const Memory& memory, uint32_t offset, uint32_t size, UploadKind kind);
    bool IsOnGpu(const Memory& memory) const; // whatever part of it is asked for, it costs nothing

    // Where a vertex shader is to write; None for an address that no export was begun for.
    BufferSlice Export(uint32_t address);
    void NoteExport(const uint8_t* data, uint32_t size);
    void RequestExport(const uint8_t* data);
    void ReadBackExport(const uint8_t* data);

    // Indices of triangles in place of a fan, quads or a strip of quads, whose vertices are numbered from 0. 32-bit.
    BufferSlice TriangleIndices(uint32_t primitive, uint32_t count, uint32_t* indices);
    // The same for a draw with indices of its own.
    BufferSlice TriangleIndices(uint32_t primitive, const uint8_t* source, uint32_t indexSize, uint32_t count,
                                uint32_t* indices);
    static bool NeedsTriangles(uint32_t primitive);

    PatchMesh Patches(uint32_t primitive, uint32_t count);

    void Forget(uint32_t address, uint32_t size); // the memory was freed
    void EndFrame(bool ages); // what isn't used gets older only when ages is set

private:
    struct StaticBuffer
    {
        BufferId buffer = BufferId::None;
        uint64_t frame = 0;
    };

    struct Read
    {
        ReadId id;
        std::vector<std::pair<uint32_t, uint32_t>> writes; // offsets and sizes of the CPU's since it began
    };

    // shadow is what the GPU's copy last had as far as the CPU knows, to tell what the game has written since.
    struct ExportBuffer
    {
        uint8_t* data;
        uint32_t size;
        BufferId buffer;
        std::vector<uint8_t> shadow;
        std::deque<Read> reads;
        bool hasRead;
    };

    struct Pattern
    {
        BufferId buffer = BufferId::None;
        uint32_t count = 0; // of triangles or patches
    };

    ExportBuffer* FindExport(uint32_t address);
    void Synchronize(ExportBuffer& target);
    void WriteRun(ExportBuffer& target, uint32_t offset, uint32_t size);
    void CollectReads(ExportBuffer& target, bool wait);
    void Drop(ExportBuffer& target);
    static uint32_t TriangleCount(uint32_t primitive, uint32_t count);

    Backend& m_backend;
    CopyAllowance& m_allowance;
    std::unordered_map<uint32_t, StaticBuffer> m_buffers; // by revision
    std::map<uint32_t, ExportBuffer> m_exports;           // by address
    std::map<uint32_t, Pattern> m_patterns;               // by primitive
    std::map<uint32_t, std::pair<Pattern, Pattern>> m_patches;
    std::vector<uint32_t> m_indices;
    std::vector<uint8_t> m_read;
    uint64_t m_frame = 0;
};
} // namespace render
