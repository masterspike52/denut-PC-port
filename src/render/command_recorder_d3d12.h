#pragma once

#include <windows.h>

#include <d3d12.h>
#include <wrl/client.h>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <type_traits>
#include <vector>

#include "render/picture_queue_d3d12.h"

// Direct3D 12's commands are noted down and then recorded on threads of their own, since the graphics driver takes most
// of that time. The queue gets everything in the order it was asked for.
namespace render
{
class CommandStream
{
public:
    // Notes down a function to call with the command list and with extra bytes, which the caller fills in where the
    // result says, before the next call.
    template <typename Command>
    std::byte* Add(const Command& command, size_t extra = 0)
    {
        static_assert(std::is_trivially_copyable_v<Command> && alignof(Command) <= kAlignment);
        constexpr size_t kCommand = AlignUp(sizeof(Header));
        constexpr size_t kExtra = kCommand + AlignUp(sizeof(Command));
        const size_t size = kExtra + AlignUp(extra);
        if (m_size - m_used < size)
            Grow(size);
        std::byte* const start = m_memory.get() + m_used;
        m_used += size;
        const auto play = [](ID3D12GraphicsCommandList* list, std::byte* at)
        { (*std::launder(reinterpret_cast<const Command*>(at + kCommand)))(list, at + kExtra); };
        new (start) Header{play, size};
        new (start + kCommand) Command(command);
        return start + kExtra;
    }

    bool IsEmpty() const { return !m_used; }
    void Clear() { m_used = 0; } // but keeps the memory
    void Play(ID3D12GraphicsCommandList* list) const;

private:
    static constexpr size_t kAlignment = 16;

    struct Header
    {
        void (*play)(ID3D12GraphicsCommandList* list, std::byte* start);
        size_t size; // up to the next one
    };

    static constexpr size_t AlignUp(size_t size) { return (size + kAlignment - 1) & ~(kAlignment - 1); }
    void Grow(size_t size);

    std::unique_ptr<std::byte[]> m_memory;
    size_t m_size = 0;
    size_t m_used = 0;
};

class CommandRecorder
{
public:
    CommandRecorder() = default;
    CommandRecorder(const CommandRecorder&) = delete;
    CommandRecorder& operator=(const CommandRecorder&) = delete;
    ~CommandRecorder() { Stop(); }

    // The fence is the one that Submit and Signal signal.
    bool Start(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Fence* fence);
    void Stop(); // once everything has been given to the queue
    bool IsStarted() const { return !m_threads.empty(); }
    const PictureQueue& Pictures() const { return m_pictures; }

    // Where to note down the next commands, until any other call here. What they point at has to stay until the fence
    // value of their Submit.
    CommandStream& Commands() { return m_part->streams.back(); }
    void Append(CommandStream& commands); // takes what's in it and leaves it empty

    // The same for what runs once before all else of the next Submit, however often that is run. Buffers are back in the
    // common state between the two.
    CommandStream& Ahead();

    // Lets a thread start on what was added so far. The rest goes to another command list, which has nothing set yet.
    void EndPart();

    void Submit(uint64_t value); // all that was added since the last one, in one go, and then signals the fence
    void Signal(uint64_t value);
    void Hurry(uint64_t value) { m_pictures.Hurry(value); }

    // What's submitted from here up to the next Present may be run several times. It shows things as they were at that
    // time, by platform::QueryCounter.
    void BeginPicture(int64_t time);
    void Present(ShownFrame frame);

private:
    struct Step;

    // Commands for one list.
    struct Part
    {
        std::vector<CommandStream> streams{1}; // never none
        Step* step = nullptr;
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> twin;
        bool hasTwin = false; // the list is recorded twice
        bool isWhole = false; // it can be executed
        uint64_t value = 0;   // the fence has it once the GPU is done with the list
    };

    // What the queue is given at once.
    struct Step
    {
        std::unique_ptr<Part> ahead;
        std::vector<std::unique_ptr<Part>> parts;
        size_t unrecorded = 0;
        QueueStep queued;
    };

    CommandStream TakeStream();
    std::unique_ptr<Part> TakePart(); // with m_mutex held, like HandOver
    void Queue(QueueStep step);
    void Queue(std::unique_ptr<Step> step);
    void HandOver();
    bool Record(Part& part, Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>& list) const;
    void Record(Part& part) const;
    void Work();

    ID3D12Device* m_device = nullptr;
    ID3D12Fence* m_fence = nullptr;
    PictureQueue m_pictures;

    // The caller's.
    std::unique_ptr<Part> m_part;
    std::unique_ptr<Part> m_ahead; // once there's something for it
    std::unique_ptr<Step> m_step; // the next Submit's
    bool m_isInPicture = false;

    std::mutex m_mutex; // for the rest, and for m_step's count
    std::condition_variable m_wake;
    std::deque<Part*> m_unrecorded;
    std::deque<std::unique_ptr<Step>> m_steps;
    std::deque<std::unique_ptr<Part>> m_used; // in the order of their values
    std::vector<CommandStream> m_streams;     // empty ones, for their memory
    bool m_ends = false;

    std::vector<std::thread> m_threads;
};
} // namespace render
