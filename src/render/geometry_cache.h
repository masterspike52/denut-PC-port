#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <utility>
#include <vector>

#include "assets/d3d_buffer.h"
#include "render/backend.h"
#include "render/copy_allowance.h"
#include "render/draw_state.h"
#include "render/flat_map.h"
#include "render/shared_buffers.h"
#include "render/sharing.h"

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
    GeometryCache(Backend& backend, CopyAllowance& allowance, Sharing& sharing)
        : m_backend(backend), m_allowance(allowance), m_sharing(sharing), m_shared(backend), m_buffers(sharing)
    {
    }

    // The first five can be used by several threads at once while the caches are shared, each with its own sink.

    // At most size bytes from the offset on; None past the end. Buffers that can change go to the sink anew each time.
    BufferSlice Slice(DrawSink& sink, const Memory& memory, uint32_t offset, uint32_t size, UploadKind kind);
    BufferSlice Keep(const Memory& memory); // the copy of one that can't change, which isn't written to again
    bool IsOnGpu(const Memory& memory) const; // whatever part of it is asked for, it costs nothing

    // Indices of triangles in place of a fan, quads or a strip of quads, whose vertices are numbered from 0. 32-bit.
    BufferSlice TriangleIndices(DrawSink& sink, uint32_t primitive, uint32_t count, uint32_t* indices);
    // The same for a draw with indices of its own.
    static BufferSlice TriangleIndices(DrawSink& sink, uint32_t primitive, const uint8_t* source, uint32_t indexSize,
                                       uint32_t count, uint32_t* indices);
    static bool NeedsTriangles(uint32_t primitive);

    // Where a vertex shader is to write; None for an address that no export was begun for.
    BufferSlice Export(uint32_t address);
    void NoteExport(const uint8_t* data, uint32_t size);
    void RequestExport(const uint8_t* data);
    void ReadBackExport(const uint8_t* data);

    PatchMesh Patches(uint32_t primitive, uint32_t count);

    void Forget(uint32_t address, uint32_t size); // the memory was freed
    void EndSharing();
    void EndFrame(bool ages); // what isn't used gets older only when ages is set

    uint32_t Drops() const { return m_drops; } // goes up when any that Keep gave are gone

private:
    struct StaticBuffer
    {
        BufferSlice slice{};
        uint64_t frame = 0;
        uint32_t address = 0; // of the game's
        bool isOnlyCopy = false; // as the game's has given up its memory
        bool isFreed = false;    // which goes at the next sweep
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

        // The first part that was compared while the caches were shared, which needn't be again until the next run.
        uint64_t comparedRun = 0;
        uint32_t comparedFrom = 0;
        uint32_t comparedTo = 0;
    };

    struct Pattern
    {
        BufferId buffer = BufferId::None;
        uint32_t count = 0; // of triangles or patches
    };

    ExportBuffer* FindExport(uint32_t address);
    BufferSlice StaticBufferOf(const Memory& memory);
    const Pattern* GrowPattern(uint32_t primitive, uint32_t triangles); // null when it can't
    void Synchronize(ExportBuffer& target, uint32_t offset, uint32_t size);
    void GiveChanges(ExportBuffer& target, uint32_t offset, uint32_t last);
    void WriteRun(ExportBuffer& target, uint32_t offset, uint32_t size);
    void CollectReads(ExportBuffer& target, bool wait);
    void Drop(ExportBuffer& target);
    static uint32_t TriangleCount(uint32_t primitive, uint32_t count);

    Backend& m_backend;
    CopyAllowance& m_allowance;
    Sharing& m_sharing;
    SharedBuffers m_shared;
    SharedMap<FlatMap<uint32_t, StaticBuffer>> m_buffers; // by revision
    std::multimap<uint32_t, uint32_t> m_places;           // the same ones' revisions, by address
    std::map<uint32_t, ExportBuffer> m_exports;           // by address
    std::map<uint32_t, Pattern> m_patterns;               // by primitive
    std::map<uint32_t, uint32_t> m_wantedPatterns; // the triangles that draws lacked while the caches were shared
    std::map<uint32_t, std::pair<Pattern, Pattern>> m_patches;
    std::vector<uint32_t> m_indices;
    std::vector<uint8_t> m_read;
    uint64_t m_frame = 0;
    uint32_t m_drops = 0;
};
} // namespace render
