#pragma once

#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

// Gives the queue what's recorded and shows the frames. Until the next frame is whole, the commands of the last one from
// BeginPicture on are run again and again, each time with things further on their way from where they were before it.
namespace render
{
// What puts everything back as it was when a picture's commands began, so that they can be run again.
struct PictureLoop
{
    struct Copy
    {
        ID3D12Resource* to;
        ID3D12Resource* from;
    };
    std::vector<D3D12_RESOURCE_BARRIER> before;
    std::vector<Copy> copies; // the buffers' need no barriers
    std::vector<D3D12_RESOURCE_BARRIER> after;
};

struct ShownFrame
{
    IDXGISwapChain3* swapChain;
    UINT syncInterval;
    UINT flags;
    ID3D12Resource* image; // of the swap chain's size and format, and ready to be copied from
    PictureLoop loop;
};

// A step for the queue, with what it has of these.
struct QueueStep
{
    ID3D12CommandList* ahead = nullptr; // run before the lists, and only once
    std::vector<ID3D12CommandList*> lists;
    std::vector<ID3D12CommandList*> twins; // the same again, as a list can't be run while it still runs
    uint64_t value = 0;                    // for the fence
    bool beginsPicture = false;
    int64_t time = 0; // of what the picture shows, by platform::QueryCounter
    std::optional<ShownFrame> frame;
};

class PictureQueue
{
public:
    PictureQueue() = default;
    PictureQueue(const PictureQueue&) = delete;
    PictureQueue& operator=(const PictureQueue&) = delete;
    ~PictureQueue() { Stop(); }

    // The steps' values go to the fence. Those of a picture only do once it isn't shown any more, as it uses what they
    // keep.
    bool Start(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Fence* fence);
    void Stop(); // once the queue has everything

    void Add(QueueStep step);
    void Hurry(uint64_t value); // someone waits for it, so nothing is held back up to there

    // The constant buffer with how much of the way from the picture before is left, from 1 to 0.
    D3D12_GPU_VIRTUAL_ADDRESS LeftAddress() const { return m_left->GetGPUVirtualAddress(); }
    uint64_t ShownCount() const { return m_shownCount.load(std::memory_order_relaxed); }

private:
    enum Kind : uint32_t
    {
        kFirst, // the first time, with all that comes ahead of the picture
        kAgain,
        kOther, // a frame without a picture
        kKindCount,
    };

    // For the few commands that each picture has of its own.
    struct Slot
    {
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> lists[2];
        uint64_t number = 0; // the picture that used it
    };

    struct Flight
    {
        uint64_t number;
        Kind kind;
        int64_t begun;
    };

    struct PictureStep
    {
        std::vector<ID3D12CommandList*> lists[2];
    };

    static constexpr uint32_t kSlots = 6;

    void Work();
    std::optional<QueueStep> Take();
    void Give(QueueStep& step);
    void Release(); // what's held for a picture, which then can't be shown again
    void BeginPicture(int64_t time);
    bool ShowAgain();
    void Show(Kind kind);

    void Execute(const std::vector<ID3D12CommandList*>& lists);
    void Signal(uint64_t value);
    ID3D12GraphicsCommandList* Open(uint32_t list);
    void Close(uint32_t list); // and gives it to the queue
    void SetLeft(ID3D12GraphicsCommandList* list, float left);

    void NoteFinished();
    int64_t NextAt(Kind kind) const; // when a picture would be done
    float LeftAt(int64_t at) const;

    ID3D12Device* m_device = nullptr;
    ID3D12CommandQueue* m_queue = nullptr;
    ID3D12Fence* m_fence = nullptr;
    HANDLE m_event = nullptr; // there may be something to do
    std::thread m_thread;
    std::atomic<uint64_t> m_hurried{0};
    std::atomic<uint64_t> m_shownCount{0};
    std::atomic<bool> m_ends{false};

    std::mutex m_mutex; // for the next two
    std::deque<QueueStep> m_steps;
    std::deque<int64_t> m_wholeAt; // since when each of the whole frames in m_steps has been there

    // The thread's.
    Microsoft::WRL::ComPtr<ID3D12Resource> m_left;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_leftUploads;
    std::byte* m_leftMemory = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Fence> m_pictureFence;
    std::array<Slot, kSlots> m_slots;
    uint64_t m_number = 0;      // of the last picture
    std::deque<Flight> m_flights; // that the GPU hasn't finished
    int64_t m_costs[kKindCount];
    int64_t m_finishedAt = 0;
    int64_t m_expected = 0; // when the last of them will be done

    std::vector<PictureStep> m_picture;
    std::optional<ShownFrame> m_frame;
    uint64_t m_signalled = 0;
    uint64_t m_held = 0;
    bool m_isInPicture = false; // between its begin and its frame
    bool m_isSpoiled = false;   // something it uses may be gone
    bool m_showsAgain = false;
    uint32_t m_turn = 0; // of the lists and their twins

    int64_t m_from = 0; // the time of the picture before
    int64_t m_to = 0;
    int64_t m_delay = 0; // how far what's shown is behind
    float m_lastLeft = 0.0f;
};
} // namespace render
