#include "render/threaded_backend.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <deque>
#include <mutex>
#include <new>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace render
{
namespace
{
constexpr size_t kAlignment = 16;
constexpr size_t kBatchBytes = 64 << 10; // noted down before the thread gets it, a dozen draws or so
constexpr size_t kKeptBytes = 1 << 20;   // batches that had to grow beyond this aren't used again
constexpr size_t kMostQueued = 64 << 20;
constexpr uint64_t kMostPresentsAhead = 1;

// Handles given out are a slot's index plus one below its generation. The highest bit is for those without a slot.
constexpr uint32_t kIndexBits = 20;
constexpr uint32_t kIndexMask = (1u << kIndexBits) - 1;
constexpr uint32_t kGenerationMask = 0x7FF;
constexpr uint32_t kSpecial = 0x80000000;
constexpr TextureId kWindowImage = static_cast<TextureId>(kSpecial);

constexpr size_t AlignUp(size_t size)
{
    return (size + kAlignment - 1) & ~(kAlignment - 1);
}

template <typename Id>
constexpr uint32_t IndexOf(Id id)
{
    return (static_cast<uint32_t>(id) & kIndexMask) - 1;
}

// The texels across and down one of a DXGI_FORMAT's blocks, and its bytes as WriteTexture takes them.
constexpr bool BlockOf(Format format, uint32_t* edge, uint32_t* bytes)
{
    struct Range
    {
        Format first;
        Format last;
        uint32_t edge;
        uint32_t bytes;
    };
    constexpr Range kRanges[] = {
        {kDepthFormat, kDepthFormat, 1, 4},
        {1, 4, 1, 16},   // four of 32 bits
        {5, 8, 1, 12},   // three of 32 bits
        {9, 22, 1, 8},   // 64 bits
        {23, 47, 1, 4},  // 32 bits
        {48, 59, 1, 2},  // 16 bits
        {60, 65, 1, 1},  // 8 bits
        {67, 67, 1, 4},  // R9G9B9E5
        {70, 72, 4, 8},  // BC1
        {73, 78, 4, 16}, // BC2 and BC3
        {79, 81, 4, 8},  // BC4
        {82, 84, 4, 16}, // BC5
        {85, 86, 1, 2},  // B5G6R5 and B5G5R5A1
        {87, 93, 1, 4},  // B8G8R8A8 and its like
        {94, 99, 4, 16}, // BC6H and BC7
        {115, 115, 1, 2}, // B4G4R4A4
    };
    for (const Range& range : kRanges)
    {
        if (format < range.first || format > range.last)
            continue;
        *edge = range.edge;
        *bytes = range.bytes;
        return true;
    }
    return false;
}

// The caller's side of a kind of handle. A slot can go to something new at once, as its old thing goes first.
template <typename Id, typename Item>
class Handles
{
public:
    Id Add(Item item)
    {
        uint32_t index;
        if (m_free.empty())
        {
            if (m_slots.size() >= kIndexMask)
                return Id::None;
            index = static_cast<uint32_t>(m_slots.size());
            m_slots.emplace_back();
        }
        else
        {
            index = m_free.front();
            m_free.pop_front();
        }
        Slot& slot = m_slots[index];
        slot.item = std::move(item);
        slot.id = static_cast<Id>(slot.generation << kIndexBits | (index + 1));
        return slot.id;
    }

    Item* Find(Id id)
    {
        const uint32_t index = IndexOf(id);
        return id != Id::None && index < m_slots.size() && m_slots[index].id == id ? &m_slots[index].item : nullptr;
    }

    bool Remove(Id id)
    {
        if (!Find(id))
            return false;
        Slot& slot = m_slots[IndexOf(id)];
        slot.item = {};
        slot.id = Id::None;
        slot.generation = (slot.generation + 1) & kGenerationMask;
        m_free.push_back(IndexOf(id));
        return true;
    }

private:
    struct Slot
    {
        Id id = Id::None;
        uint32_t generation = 0;
        Item item{};
    };

    std::vector<Slot> m_slots;
    std::deque<uint32_t> m_free;
};

// The thread's side: what the handles stand for.
template <typename Id>
class Made
{
public:
    void Set(Id id, Id real)
    {
        const uint32_t index = IndexOf(id);
        if (index >= m_entries.size())
            m_entries.resize(size_t{index} + 1);
        m_entries[index] = {id, real};
    }

    Id Find(Id id) const
    {
        const uint32_t index = IndexOf(id);
        return id != Id::None && index < m_entries.size() && m_entries[index].id == id ? m_entries[index].real : Id::None;
    }

    Id Take(Id id)
    {
        const Id real = Find(id);
        if (real != Id::None)
            m_entries[IndexOf(id)] = {};
        return real;
    }

private:
    struct Entry
    {
        Id id = Id::None;
        Id real = Id::None;
    };

    std::vector<Entry> m_entries;
};

class ThreadedBackend final : public Backend
{
public:
    explicit ThreadedBackend(std::unique_ptr<Backend> backend) : m_backend(std::move(backend))
    {
        m_backend->BackBufferSize(&m_width, &m_height);
        m_thread = std::thread([this] { Work(); });
    }

    ThreadedBackend(const ThreadedBackend&) = delete;
    ThreadedBackend& operator=(const ThreadedBackend&) = delete;

    ~ThreadedBackend() override
    {
        Publish();
        {
            const std::lock_guard lock(m_mutex);
            m_ends = true;
        }
        m_queued.notify_one();
        m_thread.join();
    }

    bool CanDrawTo(Format format) override;
    TextureId CreateTexture(const TextureDesc& desc) override;
    void DestroyTexture(TextureId texture) override;
    BufferId CreateBuffer(uint32_t size) override;
    void DestroyBuffer(BufferId buffer) override;
    ShaderId CreateShader(Stage stage, std::span<const uint8_t> bytecode) override;
    void DestroyShader(ShaderId shader) override;
    LayoutId CreateLayout(std::span<const LayoutElement> elements, ShaderId shader) override;
    void WarmPixelShaders(ShaderId vertex, std::span<const std::span<const uint8_t>> pixels,
                          uint32_t firstCount) override;

    void WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch,
                      uint32_t slicePitch) override;
    void WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size) override;
    BufferSlice Upload(UploadKind kind, const void* data, uint32_t size) override;

    bool ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch) override;
    bool ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size) override;
    ReadId BeginReadTexture(TextureId texture) override;
    ReadId BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size) override;
    ReadState FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch) override;
    void DropRead(ReadId read) override;

    void CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                     TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect) override;
    void ResolveTexture(TextureId dest, TextureId source) override;
    void ClearColor(TextureId target, const float (&color)[4]) override;
    void ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil) override;

    void Draw(const DrawCall& draw) override;
    uint32_t TakeDrawsLeftOut() override;

    void Submit() override;
    void WaitIdle() override;

    TextureId BackBuffer() override { return kWindowImage; }
    void Present(uint32_t syncInterval) override;
    void BackBufferSize(uint32_t* width, uint32_t* height) override;
    void Resize(uint32_t width, uint32_t height) override;

private:
    struct Batch
    {
        std::unique_ptr<std::byte[]> memory;
        size_t size = 0;
        size_t used = 0;
    };

    struct Header
    {
        void (*play)(ThreadedBackend& self, std::byte* start);
        size_t size; // up to the next one
    };

    // The thread fills data and then sets state, after which it's the caller's alone.
    struct Read
    {
        uint32_t rowBytes;
        uint32_t rows;
        std::unique_ptr<uint8_t[]> data;
        ReadId real = ReadId::None;
        std::atomic<ReadState> state{ReadState::Pending};
    };

    std::byte* Reserve(size_t size);
    template <typename Command>
    std::byte* Add(const Command& command, size_t extra = 0);
    void Publish();
    void Drain();
    ReadId AddRead(uint32_t rowBytes, uint32_t rows, Read** read);

    // On the thread, or on the caller's after Drain.
    void Work();
    void Play(DrawCall& draw, std::byte* lists);
    TextureId RealTexture(TextureId texture) const;
    BufferSlice RealSlice(const BufferSlice& slice) const;
    void StartRead(Read* read, ReadId real);
    void PollReads();
    void EndUploads();

    const std::unique_ptr<Backend> m_backend;

    // The caller's.
    Batch m_batch;
    Handles<TextureId, TextureDesc> m_textures;
    Handles<BufferId, uint32_t> m_buffers; // their sizes
    Handles<ShaderId, bool> m_shaders;
    Handles<ReadId, std::unique_ptr<Read>> m_reads;
    std::unordered_map<Format, bool> m_canDrawTo;
    uint32_t m_layoutCount = 0;
    uint32_t m_uploadCount = 0; // since the last submit
    uint64_t m_presentsAsked = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;

    // The thread's.
    Made<TextureId> m_madeTextures;
    Made<BufferId> m_madeBuffers;
    Made<ShaderId> m_madeShaders;
    std::vector<LayoutId> m_madeLayouts;
    std::vector<BufferSlice> m_uploads;
    std::vector<Read*> m_waitingReads;

    std::mutex m_mutex; // for the rest
    std::condition_variable m_queued;
    std::condition_variable m_played;
    std::deque<Batch> m_queue;
    std::vector<Batch> m_free;
    size_t m_queuedBytes = 0;
    uint64_t m_presents = 0;
    bool m_isPlaying = false;
    bool m_ends = false;

    std::thread m_thread;
};

// Good until the next call: what's noted down may move when there's more.
std::byte* ThreadedBackend::Reserve(size_t size)
{
    if (m_batch.used >= kBatchBytes)
        Publish();
    if (m_batch.size - m_batch.used < size)
    {
        const size_t grown = std::max({2 * kBatchBytes, 2 * m_batch.size, m_batch.used + size});
        auto memory = std::make_unique_for_overwrite<std::byte[]>(grown);
        if (m_batch.used)
            std::memcpy(memory.get(), m_batch.memory.get(), m_batch.used);
        m_batch.memory = std::move(memory);
        m_batch.size = grown;
    }
    std::byte* const place = m_batch.memory.get() + m_batch.used;
    m_batch.used += size;
    return place;
}

// Notes down a function to call with this and with extra bytes, which the caller fills in where the result says.
template <typename Command>
std::byte* ThreadedBackend::Add(const Command& command, size_t extra)
{
    static_assert(std::is_trivially_copyable_v<Command> && alignof(Command) <= kAlignment);
    constexpr size_t kCommand = AlignUp(sizeof(Header));
    constexpr size_t kExtra = kCommand + AlignUp(sizeof(Command));
    const size_t size = kExtra + AlignUp(extra);
    std::byte* const start = Reserve(size);
    const auto play = [](ThreadedBackend& self, std::byte* at)
    { (*std::launder(reinterpret_cast<Command*>(at + kCommand)))(self, at + kExtra); };
    new (start) Header{play, size};
    new (start + kCommand) Command(command);
    return start + kExtra;
}

void ThreadedBackend::Publish()
{
    if (!m_batch.used)
        return;
    {
        std::unique_lock lock(m_mutex);
        m_played.wait(lock, [&] { return m_queuedBytes < kMostQueued; });
        m_queuedBytes += m_batch.used;
        m_queue.push_back(std::exchange(m_batch, {}));
        if (!m_free.empty())
        {
            m_batch = std::move(m_free.back());
            m_free.pop_back();
        }
    }
    m_queued.notify_one();
}

// After it the thread has nothing to do, so that the backend can be called from here.
void ThreadedBackend::Drain()
{
    Publish();
    std::unique_lock lock(m_mutex);
    m_played.wait(lock, [&] { return m_queue.empty() && !m_isPlaying; });
}

void ThreadedBackend::Work()
{
    std::unique_lock lock(m_mutex);
    for (;;)
    {
        m_queued.wait(lock, [&] { return m_ends || !m_queue.empty(); });
        if (m_queue.empty())
            return;
        Batch batch = std::move(m_queue.front());
        m_queue.pop_front();
        m_isPlaying = true;
        lock.unlock();
        for (size_t at = 0; at < batch.used;)
        {
            std::byte* const start = batch.memory.get() + at;
            const Header header = *std::launder(reinterpret_cast<const Header*>(start));
            header.play(*this, start);
            at += header.size;
        }
        lock.lock();
        m_isPlaying = false;
        m_queuedBytes -= batch.used;
        if (batch.size <= kKeptBytes)
        {
            batch.used = 0;
            m_free.push_back(std::move(batch));
        }
        m_played.notify_all();
    }
}

bool ThreadedBackend::CanDrawTo(Format format)
{
    const auto [found, added] = m_canDrawTo.try_emplace(format, false);
    if (added)
    {
        Drain();
        found->second = m_backend->CanDrawTo(format);
    }
    return found->second;
}

// What can't be made is only known later. It reads as zeros then, as None does.
TextureId ThreadedBackend::CreateTexture(const TextureDesc& desc)
{
    if (!desc.width || !desc.height || !desc.depth || !desc.levels)
        return TextureId::None;
    const TextureId id = m_textures.Add(desc);
    if (id != TextureId::None)
        Add([id, desc](ThreadedBackend& self, std::byte*)
            { self.m_madeTextures.Set(id, self.m_backend->CreateTexture(desc)); });
    return id;
}

void ThreadedBackend::DestroyTexture(TextureId texture)
{
    if (m_textures.Remove(texture))
        Add([texture](ThreadedBackend& self, std::byte*)
            { self.m_backend->DestroyTexture(self.m_madeTextures.Take(texture)); });
}

BufferId ThreadedBackend::CreateBuffer(uint32_t size)
{
    const BufferId id = m_buffers.Add(size);
    if (id != BufferId::None)
        Add([id, size](ThreadedBackend& self, std::byte*)
            { self.m_madeBuffers.Set(id, self.m_backend->CreateBuffer(size)); });
    return id;
}

void ThreadedBackend::DestroyBuffer(BufferId buffer)
{
    if (m_buffers.Remove(buffer))
        Add([buffer](ThreadedBackend& self, std::byte*)
            { self.m_backend->DestroyBuffer(self.m_madeBuffers.Take(buffer)); });
}

ShaderId ThreadedBackend::CreateShader(Stage stage, std::span<const uint8_t> bytecode)
{
    if (bytecode.empty())
        return ShaderId::None;
    const ShaderId id = m_shaders.Add(true);
    if (id == ShaderId::None)
        return id;
    const size_t size = bytecode.size();
    std::byte* const copy = Add(
        [id, stage, size](ThreadedBackend& self, std::byte* code)
        {
            self.m_madeShaders.Set(id,
                                   self.m_backend->CreateShader(stage, {reinterpret_cast<const uint8_t*>(code), size}));
        },
        size);
    std::memcpy(copy, bytecode.data(), size);
    return id;
}

void ThreadedBackend::DestroyShader(ShaderId shader)
{
    if (m_shaders.Remove(shader))
        Add([shader](ThreadedBackend& self, std::byte*)
            { self.m_backend->DestroyShader(self.m_madeShaders.Take(shader)); });
}

LayoutId ThreadedBackend::CreateLayout(std::span<const LayoutElement> elements, ShaderId shader)
{
    static_assert(std::is_trivially_copyable_v<LayoutElement>);
    if (!m_shaders.Find(shader) || elements.empty())
        return LayoutId::None;
    const size_t count = elements.size();
    std::byte* const copy = Add(
        [shader, count](ThreadedBackend& self, std::byte* list)
        {
            self.m_madeLayouts.push_back(self.m_backend->CreateLayout(
                {reinterpret_cast<const LayoutElement*>(list), count}, self.m_madeShaders.Find(shader)));
        },
        elements.size_bytes());
    std::memcpy(copy, elements.data(), elements.size_bytes());
    return static_cast<LayoutId>(++m_layoutCount);
}

void ThreadedBackend::WarmPixelShaders(ShaderId vertex, std::span<const std::span<const uint8_t>> pixels,
                                       uint32_t firstCount)
{
    using Code = std::span<const uint8_t>;
    static_assert(std::is_trivially_copyable_v<Code>);
    if (pixels.empty())
        return;
    const size_t count = pixels.size();
    std::byte* const copy = Add(
        [vertex, count, firstCount](ThreadedBackend& self, std::byte* list)
        {
            self.m_backend->WarmPixelShaders(self.m_madeShaders.Find(vertex), {reinterpret_cast<const Code*>(list), count},
                                             firstCount);
        },
        pixels.size_bytes());
    std::memcpy(copy, pixels.data(), pixels.size_bytes());
}

void ThreadedBackend::WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data,
                                   uint32_t rowPitch, uint32_t slicePitch)
{
    const TextureDesc* const desc = m_textures.Find(texture);
    if (!desc || !data || level >= desc->levels)
        return;
    uint32_t edge = 0;
    uint32_t bytes = 0;
    if (!BlockOf(desc->format, &edge, &bytes))
    {
        Drain();
        m_backend->WriteTexture(RealTexture(texture), slice, level, data, rowPitch, slicePitch);
        return;
    }

    const auto blocks = [&](uint32_t size) { return (std::max(size >> level, 1u) + edge - 1) / edge; };
    const uint32_t depth = desc->kind == TextureKind::Volume ? std::max(desc->depth >> level, 1u) : slice + 1;
    if (slice >= depth)
        return;
    const uint32_t slices = depth - slice;
    const uint32_t rows = desc->kind == TextureKind::Line ? 1 : blocks(desc->height);
    const uint32_t rowBytes = std::min(blocks(desc->width) * bytes, rowPitch);
    std::byte* copy = Add([texture, slice, level, rowBytes, rows](ThreadedBackend& self, std::byte* texels)
                          { self.m_backend->WriteTexture(self.RealTexture(texture), slice, level, texels, rowBytes,
                                                         rowBytes * rows); },
                          size_t{rowBytes} * rows * slices);
    for (uint32_t z = 0; z < slices; ++z)
    {
        const std::byte* from = static_cast<const std::byte*>(data) + size_t{slicePitch} * z;
        if (rowBytes == rowPitch)
        {
            std::memcpy(copy, from, size_t{rowBytes} * rows);
            copy += size_t{rowBytes} * rows;
            continue;
        }
        for (uint32_t row = 0; row < rows; ++row, from += rowPitch, copy += rowBytes)
            std::memcpy(copy, from, rowBytes);
    }
}

void ThreadedBackend::WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    const uint32_t* const whole = m_buffers.Find(buffer);
    if (!whole || !data || !size || offset >= *whole)
        return;
    size = std::min(size, *whole - offset);
    std::byte* const copy = Add([buffer, offset, size](ThreadedBackend& self, std::byte* bytes)
                                { self.m_backend->WriteBuffer(self.m_madeBuffers.Find(buffer), offset, bytes, size); },
                                size);
    std::memcpy(copy, data, size);
}

BufferSlice ThreadedBackend::Upload(UploadKind kind, const void* data, uint32_t size)
{
    if (!data || !size)
        return {};
    std::byte* const copy = Add([kind, size](ThreadedBackend& self, std::byte* bytes)
                                { self.m_uploads.push_back(self.m_backend->Upload(kind, bytes, size)); },
                                size);
    std::memcpy(copy, data, size);
    return {static_cast<BufferId>(kSpecial | m_uploadCount++), 0, size};
}

bool ThreadedBackend::ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch)
{
    Drain();
    return m_backend->ReadTexture(RealTexture(texture), slice, level, out, rowPitch);
}

bool ThreadedBackend::ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size)
{
    Drain();
    return m_backend->ReadBuffer(m_madeBuffers.Find(buffer), offset, out, size);
}

ReadId ThreadedBackend::AddRead(uint32_t rowBytes, uint32_t rows, Read** read)
{
    auto added = std::make_unique<Read>();
    added->rowBytes = rowBytes;
    added->rows = rows;
    added->data = std::make_unique_for_overwrite<uint8_t[]>(size_t{rowBytes} * rows);
    *read = added.get();
    return m_reads.Add(std::move(added));
}

ReadId ThreadedBackend::BeginReadTexture(TextureId texture)
{
    const TextureDesc* const desc = m_textures.Find(texture);
    uint32_t edge = 0;
    uint32_t bytes = 0;
    if (!desc || desc->kind != TextureKind::Flat || desc->samples > 1 || desc->format == kDepthFormat ||
        !BlockOf(desc->format, &edge, &bytes))
        return ReadId::None;
    Read* read = nullptr;
    const ReadId id = AddRead((desc->width + edge - 1) / edge * bytes, (desc->height + edge - 1) / edge, &read);
    if (id != ReadId::None)
        Add([texture, read](ThreadedBackend& self, std::byte*)
            { self.StartRead(read, self.m_backend->BeginReadTexture(self.RealTexture(texture))); });
    return id;
}

ReadId ThreadedBackend::BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size)
{
    const uint32_t* const whole = m_buffers.Find(buffer);
    if (!whole || !size || offset > *whole || size > *whole - offset)
        return ReadId::None;
    Read* read = nullptr;
    const ReadId id = AddRead(size, 1, &read);
    if (id != ReadId::None)
        Add([buffer, offset, size, read](ThreadedBackend& self, std::byte*)
            { self.StartRead(read, self.m_backend->BeginReadBuffer(self.m_madeBuffers.Find(buffer), offset, size)); });
    return id;
}

ReadState ThreadedBackend::FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch)
{
    const std::unique_ptr<Read>* const found = m_reads.Find(read);
    if (!found)
        return ReadState::Failed;
    Read& pending = **found;
    ReadState state = pending.state.load(std::memory_order_acquire);
    if (state == ReadState::Pending && wait)
    {
        Drain();
        state = pending.state.load(std::memory_order_acquire);
        if (state == ReadState::Pending)
        {
            state = m_backend->FinishRead(pending.real, true, pending.data.get(), pending.rowBytes);
            std::erase(m_waitingReads, &pending);
        }
    }
    if (state == ReadState::Pending)
        return state;
    for (uint32_t row = 0; state == ReadState::Done && row < pending.rows; ++row)
        std::memcpy(static_cast<uint8_t*>(out) + size_t{rowPitch} * row,
                    pending.data.get() + size_t{pending.rowBytes} * row, pending.rowBytes);
    m_reads.Remove(read);
    return state;
}

void ThreadedBackend::DropRead(ReadId read)
{
    std::unique_ptr<Read>* const found = m_reads.Find(read);
    if (!found)
        return;
    Read* const dropped = found->release();
    m_reads.Remove(read);
    Add(
        [dropped](ThreadedBackend& self, std::byte*)
        {
            if (std::erase(self.m_waitingReads, dropped))
                self.m_backend->DropRead(dropped->real);
            delete dropped;
        });
}

void ThreadedBackend::StartRead(Read* read, ReadId real)
{
    read->real = real;
    if (real == ReadId::None)
        read->state.store(ReadState::Failed, std::memory_order_release);
    else
        m_waitingReads.push_back(read);
}

void ThreadedBackend::PollReads()
{
    std::erase_if(m_waitingReads,
                  [&](Read* read)
                  {
                      const ReadState state =
                          m_backend->FinishRead(read->real, false, read->data.get(), read->rowBytes);
                      if (state == ReadState::Pending)
                          return false;
                      read->state.store(state, std::memory_order_release);
                      return true;
                  });
}

void ThreadedBackend::CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX,
                                  uint32_t destY, TextureId source, uint32_t sourceSlice, uint32_t sourceLevel,
                                  const Rect& rect)
{
    Add([=](ThreadedBackend& self, std::byte*)
        {
            self.m_backend->CopyTexture(self.RealTexture(dest), destSlice, destLevel, destX, destY,
                                        self.RealTexture(source), sourceSlice, sourceLevel, rect);
        });
}

void ThreadedBackend::ResolveTexture(TextureId dest, TextureId source)
{
    Add([dest, source](ThreadedBackend& self, std::byte*)
        { self.m_backend->ResolveTexture(self.RealTexture(dest), self.RealTexture(source)); });
}

void ThreadedBackend::ClearColor(TextureId target, const float (&color)[4])
{
    Add([target, color](ThreadedBackend& self, std::byte*)
        { self.m_backend->ClearColor(self.RealTexture(target), color); });
}

void ThreadedBackend::ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil)
{
    Add([=](ThreadedBackend& self, std::byte*)
        { self.m_backend->ClearDepth(self.RealTexture(target), clearDepth, clearStencil, depth, stencil); });
}

void ThreadedBackend::Draw(const DrawCall& draw)
{
    std::byte* lists = Add([copy = draw](ThreadedBackend& self, std::byte* data) mutable { self.Play(copy, data); },
                           draw.textures.size_bytes() + draw.samplers.size_bytes() + draw.raw.size_bytes() +
                               draw.memory.size_bytes());
    const auto put = [&](const auto& list)
    {
        if (!list.empty())
            std::memcpy(lists, list.data(), list.size_bytes());
        lists += list.size_bytes();
    };
    put(draw.textures);
    put(draw.samplers);
    put(draw.raw);
    put(draw.memory);
}

TextureId ThreadedBackend::RealTexture(TextureId texture) const
{
    return texture == kWindowImage ? m_backend->BackBuffer() : m_madeTextures.Find(texture);
}

BufferSlice ThreadedBackend::RealSlice(const BufferSlice& slice) const
{
    const uint32_t id = static_cast<uint32_t>(slice.buffer);
    if (!(id & kSpecial))
        return {m_madeBuffers.Find(slice.buffer), slice.offset, slice.size};
    const uint32_t index = id & ~kSpecial;
    if (index >= m_uploads.size() || m_uploads[index].buffer == BufferId::None)
        return {};
    return {m_uploads[index].buffer, m_uploads[index].offset + slice.offset, slice.size};
}

// Puts what the handles stand for in their place. The lists come one after the other, as Draw put them.
void ThreadedBackend::Play(DrawCall& draw, std::byte* lists)
{
    const auto take = [&]<typename Binding>(std::span<const Binding>& list)
    {
        static_assert(sizeof(Binding) % 4 == 0 && alignof(Binding) <= 4);
        const std::span<Binding> copied(reinterpret_cast<Binding*>(lists), list.size());
        lists += list.size_bytes();
        list = copied;
        return copied;
    };
    for (TextureBinding& binding : take(draw.textures))
        binding.texture = RealTexture(binding.texture);
    take(draw.samplers);
    for (RawBinding& binding : take(draw.raw))
        binding.slice = RealSlice(binding.slice);
    for (RawBinding& binding : take(draw.memory))
        binding.slice = RealSlice(binding.slice);

    // A stage or a layout that couldn't be made isn't the same as one the draw does without.
    PipelineState& pipeline = draw.pipeline;
    bool isWhole = true;
    for (ShaderId* const shader : {&pipeline.vertex, &pipeline.geometry, &pipeline.pixel})
    {
        const ShaderId real = m_madeShaders.Find(*shader);
        isWhole &= (real == ShaderId::None) == (*shader == ShaderId::None);
        *shader = real;
    }
    if (pipeline.layout != LayoutId::None)
    {
        pipeline.layout = m_madeLayouts[static_cast<size_t>(pipeline.layout) - 1];
        isWhole &= pipeline.layout != LayoutId::None;
    }
    if (!isWhole)
        return;
    draw.generalPixel = m_madeShaders.Find(draw.generalPixel);

    for (TextureId& target : draw.targets)
        target = RealTexture(target);
    draw.depthTarget = RealTexture(draw.depthTarget);
    for (VertexBufferBinding& binding : draw.vertexBuffers)
        binding.slice = RealSlice(binding.slice);
    draw.indices = RealSlice(draw.indices);
    for (BufferSlice (&stage)[kConstantSlots] : draw.constants)
    {
        for (BufferSlice& slice : stage)
            slice = RealSlice(slice);
    }
    m_backend->Draw(draw);
}

uint32_t ThreadedBackend::TakeDrawsLeftOut()
{
    Drain();
    return m_backend->TakeDrawsLeftOut();
}

void ThreadedBackend::EndUploads()
{
    m_uploads.clear();
    PollReads();
}

void ThreadedBackend::Submit()
{
    Add(
        [](ThreadedBackend& self, std::byte*)
        {
            self.m_backend->Submit();
            self.EndUploads();
        });
    m_uploadCount = 0;
    Publish();
}

void ThreadedBackend::WaitIdle()
{
    Drain();
    m_backend->WaitIdle();
}

void ThreadedBackend::Present(uint32_t syncInterval)
{
    Add(
        [syncInterval](ThreadedBackend& self, std::byte*)
        {
            self.m_backend->Present(syncInterval);
            self.EndUploads();
            {
                const std::lock_guard lock(self.m_mutex);
                ++self.m_presents;
            }
            self.m_played.notify_all();
        });
    m_uploadCount = 0;
    ++m_presentsAsked;
    Publish();
    std::unique_lock lock(m_mutex);
    m_played.wait(lock, [&] { return m_presentsAsked - m_presents <= kMostPresentsAhead; });
}

void ThreadedBackend::BackBufferSize(uint32_t* width, uint32_t* height)
{
    *width = m_width;
    *height = m_height;
}

void ThreadedBackend::Resize(uint32_t width, uint32_t height)
{
    Drain();
    m_backend->Resize(width, height);
    m_backend->BackBufferSize(&m_width, &m_height);
}
} // namespace

std::unique_ptr<Backend> MakeThreadedBackend(std::unique_ptr<Backend> backend)
{
    return std::make_unique<ThreadedBackend>(std::move(backend));
}
} // namespace render
