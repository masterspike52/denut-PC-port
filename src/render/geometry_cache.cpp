#include "render/geometry_cache.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstring>
#include <iterator>

#include "assets/asset_data.h"
#include "platform/low_address.h"

namespace render
{
namespace
{
constexpr uint64_t kSweepFrames = 60;
constexpr uint64_t kUnusedFrames = 18000; // most go before, with the memory they're copies of
constexpr uint32_t kWord = 4;
constexpr uint32_t kCompareBytes = 256;
constexpr size_t kMostReads = 3;
constexpr uint32_t kLeastTriangles = 1024;
constexpr uint32_t kLeastPatches = 64;
constexpr uint32_t kQuadLevel = 15; // the greatest the hardware has, which the game asks for
constexpr uint32_t kTriangleLevel = 8;

struct PatchVertex
{
    float first[3];
    float second;
};
static_assert(sizeof(PatchVertex) == kPatchVertexSize && offsetof(PatchVertex, second) == kPatchSecondOffset);

uint32_t AddressOf(const uint8_t* data)
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data));
}

// Vertices that come with a draw are in an arena, which can be anywhere.
bool IsInLowHeap(const uint8_t* data)
{
    return platform::IsLowPointer(data);
}

// Calls add with the three places in the draw of each triangle's vertices.
template <typename Add>
void ForEachTriangle(uint32_t primitive, uint32_t triangles, Add add)
{
    for (uint32_t i = 0; i < triangles; ++i)
    {
        const uint32_t half = i & 1;
        if (primitive == kTriangleFan)
        {
            add(0, i + 1, i + 2);
        }
        else if (primitive == kQuadList)
        {
            const uint32_t quad = i / 2 * 4;
            add(quad, quad + 1 + half, quad + 2 + half);
        }
        else
        {
            const uint32_t quad = i / 2 * 2;
            if (half)
                add(quad, quad + 3, quad + 2);
            else
                add(quad, quad + 1, quad + 3);
        }
    }
}

void AddQuadPatch(uint32_t patch, std::vector<PatchVertex>& vertices, std::vector<uint32_t>& indices)
{
    constexpr uint32_t kEdge = kQuadLevel + 1;
    const auto base = static_cast<uint32_t>(vertices.size());
    for (uint32_t y = 0; y < kEdge; ++y)
    {
        for (uint32_t x = 0; x < kEdge; ++x)
            vertices.push_back({{static_cast<float>(patch), static_cast<float>(x) / kQuadLevel,
                                 static_cast<float>(y) / kQuadLevel},
                                0.0f});
    }
    for (uint32_t y = 0; y < kQuadLevel; ++y)
    {
        for (uint32_t x = 0; x < kQuadLevel; ++x)
        {
            const uint32_t corner = base + y * kEdge + x;
            indices.insert(indices.end(),
                           {corner, corner + 1, corner + kEdge + 1, corner, corner + kEdge + 1, corner + kEdge});
        }
    }
}

// The shaders weigh the patch's first corner by z, the second by y and the third by x.
void AddTrianglePatch(uint32_t patch, std::vector<PatchVertex>& vertices, std::vector<uint32_t>& indices)
{
    const auto base = static_cast<uint32_t>(vertices.size());
    const auto at = [&](uint32_t second, uint32_t third)
    { return base + third * (kTriangleLevel + 1) - third * (third - 1) / 2 + second; };
    for (uint32_t third = 0; third <= kTriangleLevel; ++third)
    {
        for (uint32_t second = 0; second + third <= kTriangleLevel; ++second)
        {
            const uint32_t first = kTriangleLevel - second - third;
            vertices.push_back({{static_cast<float>(third) / kTriangleLevel, static_cast<float>(second) / kTriangleLevel,
                                 static_cast<float>(first) / kTriangleLevel},
                                static_cast<float>(patch)});
        }
    }
    for (uint32_t third = 0; third < kTriangleLevel; ++third)
    {
        for (uint32_t second = 0; second + third < kTriangleLevel; ++second)
        {
            indices.insert(indices.end(), {at(second, third), at(second + 1, third), at(second, third + 1)});
            if (second + third + 1 < kTriangleLevel)
                indices.insert(indices.end(),
                               {at(second + 1, third), at(second + 1, third + 1), at(second, third + 1)});
        }
    }
}
} // namespace

GeometryCache::ExportBuffer* GeometryCache::FindExport(uint32_t address)
{
    auto found = m_exports.upper_bound(address);
    if (found == m_exports.begin())
        return nullptr;
    --found;
    return address - found->first < found->second.size ? &found->second : nullptr;
}

BufferSlice GeometryCache::StaticBufferOf(const Memory& memory)
{
    if (StaticBuffer* const found = m_buffers.Find(memory.revision))
    {
        Touch(found->frame, m_frame);
        return found->slice;
    }
    const std::lock_guard lock(m_sharing.mutex);
    if (const StaticBuffer* const added = m_buffers.FindAdded(memory.revision))
        return added->slice;
    BufferSlice slice{};
    m_allowance.Use(
        [&]
        {
            const assets::AssetDataUse use(memory.data);
            slice = m_shared.Add(memory.data, memory.size);
        });
    if (slice.buffer != BufferId::None)
    {
        const uint32_t address = IsInLowHeap(memory.data) ? AddressOf(memory.data) : 0;
        const bool isOnlyCopy = address && assets::AssetData_GiveUp(memory.data, memory.size);
        m_buffers.Add(memory.revision, {slice, m_frame, address, isOnlyCopy});
        if (address)
            m_places.emplace(address, memory.revision);
    }
    return slice;
}

BufferSlice GeometryCache::Slice(DrawSink& sink, const Memory& memory, uint32_t offset, uint32_t size, UploadKind kind)
{
    if (!memory.data || offset >= memory.size || !size)
        return {};
    const uint8_t* const data = memory.data + offset;
    size = std::min(size, memory.size - offset);

    if (ExportBuffer* const target = IsInLowHeap(data) ? FindExport(AddressOf(data)) : nullptr)
    {
        const uint32_t at = AddressOf(data) - AddressOf(target->data);
        if (kind != UploadKind::Raw || at % kRawAlignment == 0)
        {
            const uint32_t read = std::min(size, target->size - at);
            Synchronize(*target, at, read);
            return {target->buffer, at, read};
        }
    }
    else if (memory.revision && (kind != UploadKind::Raw || offset % kRawAlignment == 0))
    {
        const BufferSlice whole = StaticBufferOf(memory);
        return whole.buffer == BufferId::None ? BufferSlice{} : BufferSlice{whole.buffer, whole.offset + offset, size};
    }
    if (memory.revision)
        assets::AssetData_Keep(data);
    return sink.Upload(kind, data, size);
}

BufferSlice GeometryCache::Keep(const Memory& memory)
{
    return memory.data && memory.size && memory.revision ? StaticBufferOf(memory) : BufferSlice{};
}

bool GeometryCache::IsOnGpu(const Memory& memory) const
{
    if (!memory.data || memory.revision)
        return true;
    if (!IsInLowHeap(memory.data))
        return false;
    const uint32_t address = AddressOf(memory.data);
    const auto after = m_exports.upper_bound(address);
    return after != m_exports.begin() && address - std::prev(after)->first < std::prev(after)->second.size;
}

BufferSlice GeometryCache::Export(uint32_t address)
{
    ExportBuffer* const target = FindExport(address);
    if (!target)
        return {};
    Synchronize(*target, 0, target->size);
    const uint32_t offset = address - AddressOf(target->data);
    if (offset % kRawAlignment)
        return {};
    return {target->buffer, offset, target->size - offset};
}

void GeometryCache::Drop(ExportBuffer& target)
{
    for (const Read& read : target.reads)
        m_backend.DropRead(read.id);
    m_backend.DestroyBuffer(target.buffer);
}

void GeometryCache::NoteExport(const uint8_t* data, uint32_t size)
{
    size &= ~(kWord - 1);
    if (!data || !size)
        return;
    const uint32_t address = AddressOf(data);
    const auto found = m_exports.find(address);
    if (found != m_exports.end())
    {
        if (found->second.size >= size)
            return;
        Drop(found->second);
        m_exports.erase(found);
    }
    const BufferId buffer = m_backend.CreateBuffer(size);
    if (buffer == BufferId::None)
        return;
    // The game may be writing there, so the GPU gets what the shadow got.
    ExportBuffer& target = m_exports[address];
    target = {const_cast<uint8_t*>(data), size, buffer, {data, data + size}, {}, false};
    m_backend.WriteBuffer(buffer, 0, target.shadow.data(), size);
}

void GeometryCache::WriteRun(ExportBuffer& target, uint32_t offset, uint32_t size)
{
    std::memcpy(target.shadow.data() + offset, target.data + offset, size);
    m_backend.WriteBuffer(target.buffer, offset, target.shadow.data() + offset, size);
    for (Read& read : target.reads)
        read.writes.emplace_back(offset, size);
}

// Makes the GPU's copy what the game has there now. Many draws read the same part, so a run compares that only once.
void GeometryCache::Synchronize(ExportBuffer& target, uint32_t offset, uint32_t size)
{
    const uint32_t last = std::min(offset + size, target.size);
    if (offset >= last)
        return;
    const std::atomic_ref<uint64_t> compared(target.comparedRun);
    if (m_sharing.isOn && compared.load(std::memory_order_acquire) == m_sharing.run && offset >= target.comparedFrom &&
        last <= target.comparedTo)
        return;
    const bool isSame = !std::memcmp(target.data + offset, target.shadow.data() + offset, last - offset);
    if (isSame && !m_sharing.isOn)
        return;
    const std::lock_guard lock(m_sharing.mutex);
    if (!isSame)
        GiveChanges(target, offset, last);
    if (!m_sharing.isOn || compared.load(std::memory_order_relaxed) == m_sharing.run)
        return;
    target.comparedFrom = offset;
    target.comparedTo = last;
    compared.store(m_sharing.run, std::memory_order_release);
}

// Gives the GPU the words the game has written since the last time, in the blocks that the range touches. The shadow
// keeps the others different until something reads them.
void GeometryCache::GiveChanges(ExportBuffer& target, uint32_t offset, uint32_t last)
{
    const uint8_t* const shadow = target.shadow.data();
    uint32_t start = 0;
    uint32_t end = 0;
    bool running = false;
    for (uint32_t block = offset / kCompareBytes * kCompareBytes; block < last; block += kCompareBytes)
    {
        end = std::min(block + kCompareBytes, target.size);
        if (!std::memcmp(target.data + block, shadow + block, end - block))
        {
            if (running)
                WriteRun(target, start, block - start);
            running = false;
            continue;
        }
        for (uint32_t at = block; at < end; at += kWord)
        {
            const bool same = !std::memcmp(target.data + at, shadow + at, kWord);
            if (running && same)
                WriteRun(target, start, at - start);
            else if (!running && !same)
                start = at;
            running = !same;
        }
    }
    if (running)
        WriteRun(target, start, end - start);
}

// What has come goes to the words the game hasn't written itself since. It may be writing now, and must not lose that.
void GeometryCache::CollectReads(ExportBuffer& target, bool wait)
{
    while (!target.reads.empty())
    {
        Read& read = target.reads.front();
        m_read.resize(target.size);
        const ReadState state = m_backend.FinishRead(read.id, wait && !target.hasRead, m_read.data(), target.size);
        if (state == ReadState::Pending)
            return;
        if (state == ReadState::Done)
        {
            for (const auto& [offset, size] : read.writes)
                std::memcpy(m_read.data() + offset, target.shadow.data() + offset, size);
            for (uint32_t at = 0; at < target.size; at += kWord)
            {
                uint32_t before;
                uint32_t after;
                std::memcpy(&before, target.shadow.data() + at, kWord);
                std::memcpy(&after, m_read.data() + at, kWord);
                if (before != after)
                    std::atomic_ref(*reinterpret_cast<uint32_t*>(target.data + at)).compare_exchange_strong(before, after);
            }
            std::memcpy(target.shadow.data(), m_read.data(), target.size);
            target.hasRead = true;
        }
        target.reads.pop_front();
    }
}

void GeometryCache::RequestExport(const uint8_t* data)
{
    ExportBuffer* const target = FindExport(AddressOf(data));
    if (!target)
        return;
    if (target->reads.size() >= kMostReads)
        CollectReads(*target, false);
    if (target->reads.size() >= kMostReads)
        return;
    const ReadId read = m_backend.BeginReadBuffer(target->buffer, 0, target->size);
    if (read != ReadId::None)
        target->reads.push_back({read, {}});
}

void GeometryCache::ReadBackExport(const uint8_t* data)
{
    ExportBuffer* const target = FindExport(AddressOf(data));
    if (!target)
        return;
    if (!target->hasRead && target->reads.empty())
        RequestExport(data);
    CollectReads(*target, true);
}

bool GeometryCache::NeedsTriangles(uint32_t primitive)
{
    return primitive == kTriangleFan || primitive == kQuadList || primitive == kQuadStrip;
}

uint32_t GeometryCache::TriangleCount(uint32_t primitive, uint32_t count)
{
    switch (primitive)
    {
    case kTriangleFan:
        return count < 3 ? 0 : count - 2;
    case kQuadList:
        return count / 4 * 2;
    case kQuadStrip:
        return count < 4 ? 0 : (count - 2) / 2 * 2;
    default:
        return 0;
    }
}

const GeometryCache::Pattern* GeometryCache::GrowPattern(uint32_t primitive, uint32_t triangles)
{
    Pattern& pattern = m_patterns[primitive];
    const uint32_t room = std::bit_ceil(std::max(triangles, kLeastTriangles));
    m_indices.clear();
    ForEachTriangle(primitive, room, [&](uint32_t a, uint32_t b, uint32_t c)
                    { m_indices.insert(m_indices.end(), {a, b, c}); });
    const auto bytes = static_cast<uint32_t>(m_indices.size() * sizeof(uint32_t));
    m_backend.DestroyBuffer(pattern.buffer);
    pattern = {m_backend.CreateBuffer(bytes), room};
    if (pattern.buffer == BufferId::None)
    {
        pattern = {};
        return nullptr;
    }
    m_backend.WriteBuffer(pattern.buffer, 0, m_indices.data(), bytes);
    return &pattern;
}

// While the caches are shared, other threads may be drawing with the pattern there is, so it only grows afterwards.
BufferSlice GeometryCache::TriangleIndices(DrawSink& sink, uint32_t primitive, uint32_t count, uint32_t* indices)
{
    const uint32_t triangles = TriangleCount(primitive, count);
    *indices = triangles * 3;
    if (!triangles)
        return {};
    const uint32_t bytes = *indices * static_cast<uint32_t>(sizeof(uint32_t));
    const auto found = m_patterns.find(primitive);
    const Pattern* pattern = found != m_patterns.end() && found->second.count >= triangles ? &found->second : nullptr;
    if (!pattern && m_sharing.isOn)
    {
        {
            const std::lock_guard lock(m_sharing.mutex);
            uint32_t& wanted = m_wantedPatterns[primitive];
            wanted = std::max(wanted, triangles);
        }
        std::vector<uint32_t> own;
        ForEachTriangle(primitive, triangles,
                        [&](uint32_t a, uint32_t b, uint32_t c) { own.insert(own.end(), {a, b, c}); });
        return sink.Upload(UploadKind::Geometry, own.data(), bytes);
    }
    if (!pattern)
        pattern = GrowPattern(primitive, triangles);
    return pattern ? BufferSlice{pattern->buffer, 0, bytes} : BufferSlice{};
}

BufferSlice GeometryCache::TriangleIndices(DrawSink& sink, uint32_t primitive, const uint8_t* source,
                                           uint32_t indexSize, uint32_t count, uint32_t* indices)
{
    const uint32_t triangles = TriangleCount(primitive, count);
    *indices = triangles * 3;
    if (!triangles)
        return {};
    const auto at = [&](uint32_t place)
    {
        uint32_t index = 0; // little-endian, so a 16-bit one goes to its low half
        std::memcpy(&index, source + size_t{place} * indexSize, indexSize);
        return index;
    };
    thread_local std::vector<uint32_t> made; // kept for its memory
    made.clear();
    ForEachTriangle(primitive, triangles, [&](uint32_t a, uint32_t b, uint32_t c)
                    { made.insert(made.end(), {at(a), at(b), at(c)}); });
    return sink.Upload(UploadKind::Geometry, made.data(), static_cast<uint32_t>(made.size() * sizeof(uint32_t)));
}

PatchMesh GeometryCache::Patches(uint32_t primitive, uint32_t count)
{
    const bool quads = primitive == kQuadPatch;
    const uint32_t level = quads ? kQuadLevel : kTriangleLevel;
    const uint32_t verticesPerPatch = (level + 1) * (quads ? level + 1 : level + 2) / (quads ? 1 : 2);
    const uint32_t indicesPerPatch = level * level * (quads ? 6 : 3);
    auto& [vertices, indices] = m_patches[primitive];
    if (vertices.count < count)
    {
        const uint32_t room = std::bit_ceil(std::max(count, kLeastPatches));
        std::vector<PatchVertex> corners;
        m_indices.clear();
        for (uint32_t patch = 0; patch < room; ++patch)
        {
            if (quads)
                AddQuadPatch(patch, corners, m_indices);
            else
                AddTrianglePatch(patch, corners, m_indices);
        }
        const auto vertexBytes = static_cast<uint32_t>(corners.size() * sizeof(PatchVertex));
        const auto indexBytes = static_cast<uint32_t>(m_indices.size() * sizeof(uint32_t));
        m_backend.DestroyBuffer(vertices.buffer);
        m_backend.DestroyBuffer(indices.buffer);
        vertices = {m_backend.CreateBuffer(vertexBytes), room};
        indices = {m_backend.CreateBuffer(indexBytes), room};
        if (vertices.buffer == BufferId::None || indices.buffer == BufferId::None)
        {
            m_backend.DestroyBuffer(vertices.buffer);
            m_backend.DestroyBuffer(indices.buffer);
            vertices = {};
            indices = {};
            return {};
        }
        m_backend.WriteBuffer(vertices.buffer, 0, corners.data(), vertexBytes);
        m_backend.WriteBuffer(indices.buffer, 0, m_indices.data(), indexBytes);
    }
    return {vertices.buffer, indices.buffer, verticesPerPatch, indicesPerPatch};
}

void GeometryCache::Forget(uint32_t address, uint32_t size)
{
    auto found = m_exports.lower_bound(address);
    while (found != m_exports.end() && found->first - address < size)
    {
        Drop(found->second);
        found = m_exports.erase(found);
    }
    auto place = m_places.lower_bound(address);
    while (place != m_places.end() && place->first - address < size)
    {
        if (StaticBuffer* const buffer = m_buffers.Find(place->second))
            buffer->isFreed = true;
        place = m_places.erase(place);
    }
}

void GeometryCache::EndSharing()
{
    m_buffers.EndSharing();
    for (const auto& [primitive, triangles] : m_wantedPatterns)
        GrowPattern(primitive, triangles);
    m_wantedPatterns.clear();
}

void GeometryCache::EndFrame(bool ages)
{
    for (auto& [address, target] : m_exports)
        CollectReads(target, false);
    if (!ages)
        return;
    m_shared.EndFrame();
    if (++m_frame % kSweepFrames)
        return;
    m_buffers.All().EraseIf(
        [&](const auto& entry)
        {
            const StaticBuffer& buffer = entry.second;
            if (!buffer.isFreed && (buffer.isOnlyCopy || m_frame - buffer.frame < kUnusedFrames))
                return false;
            if (!buffer.isFreed)
            {
                const auto [from, to] = m_places.equal_range(buffer.address);
                const auto place =
                    std::find_if(from, to, [&](const auto& other) { return other.second == entry.first; });
                if (place != to)
                    m_places.erase(place);
            }
            m_shared.Free(buffer.slice);
            ++m_drops;
            return true;
        });
}
} // namespace render
