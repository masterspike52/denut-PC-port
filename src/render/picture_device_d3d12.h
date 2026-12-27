#pragma once

#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "render/card_clock.h"
#include "render/command_recorder.h"

// Direct3D 12's part of CommandRecorder and PictureQueue.
namespace render
{
class ListClockD3D12 final : public ListClock
{
public:
    static std::unique_ptr<ListClockD3D12> Make(ID3D12Device* device); // or null
    void OpenList(ID3D12GraphicsCommandList* list);

private:
    void Begin() override {}
    void Note(uint32_t index) override { m_list->EndQuery(m_queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, index); }
    void End(uint32_t count) override;
    bool Read(std::span<uint64_t> times) const override;

    ID3D12GraphicsCommandList* m_list = nullptr;
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_queries;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_results;
    const uint64_t* m_times = nullptr; // what m_results has
};

// Among a list's commands, when it has a clock: draws come from here on, or something else does.
void NoteDraws(bool areDraws);

class PictureDeviceD3D12
{
public:
    struct List
    {
        ID3D12GraphicsCommandList* list = nullptr;
        ListClock* clock = nullptr; // or null when it isn't timed
    };
    using Recording = ID3D12GraphicsCommandList*;

    // What puts everything back as it was when a picture's commands began, so that they can be run again.
    struct Loop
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

    struct Frame : ShownFrame
    {
        IDXGISwapChain3* swapChain = nullptr;
        UINT flags = 0;
        ID3D12Resource* image = nullptr; // of the swap chain's size and format, and ready to be copied from
        Loop loop;
    };

    struct Kept
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> image;
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
    };

    class Lists
    {
    public:
        bool Record(const PictureDeviceD3D12& device, const std::vector<CommandStream<Recording>>& streams, bool hasTwin);
        List First() const { return m_recorded[0]; }
        List Twin() const { return m_recorded[1]; }

    private:
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> m_allocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_lists[2];
        std::unique_ptr<ListClockD3D12> m_clocks[2]; // once they're needed
        List m_recorded[2];
    };

    // The fence is the one that Signal signals.
    bool Start(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Fence* fence);

    // The constant buffer with how much of the way from the picture before is left, from 1 to 0.
    D3D12_GPU_VIRTUAL_ADDRESS LeftAddress() const { return m_left->GetGPUVirtualAddress(); }
    uint64_t DoneValue() const { return m_fence->GetCompletedValue(); } // on any thread

    void Execute(const std::vector<List>& lists, bool hasMore);
    void Signal(uint64_t value) { m_queue->Signal(m_fence, value); }
    void SignalPicture(uint64_t number)
    {
        m_queue->Signal(m_pictureFence.Get(), number);
        m_clock.EndPicture(number);
    }
    uint64_t DonePicture() const { return m_pictureFence->GetCompletedValue(); }
    void NoteDone(uint64_t number) { m_clock.NoteDone(number); }
    CardTimes TakeTimes() { return m_clock.Take(); } // on any thread
    void WaitForPicture(uint64_t number) { m_pictureFence->SetEventOnCompletion(number, nullptr); } // which waits
    void SetEventAt(uint64_t number, platform::Event* event) // which is a HANDLE on Windows
    {
        m_pictureFence->SetEventOnCompletion(number, reinterpret_cast<HANDLE>(event));
    }

    void BeginPicture(uint64_t number, const Frame* again, float left);
    void CopyToWindow(uint64_t number, const Frame& frame);
    bool Present(const Frame& frame, uint32_t syncInterval);

    uint32_t MostKept(const Frame& frame) const;
    std::unique_ptr<Kept> MakeKept(const Frame& frame) const;
    Frame Keep(Kept& kept, const Frame& frame);

private:
    // For the few commands that each picture has of its own.
    struct Slot
    {
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> lists[2];
        std::unique_ptr<ListClockD3D12> clocks[2]; // once they're needed
        uint64_t number = 0;                       // the picture that used it
    };

    static constexpr uint32_t kSlots = 6;

    List WithClock(ID3D12GraphicsCommandList* list, std::unique_ptr<ListClockD3D12>& clock) const; // when it's to be timed
    List Open(uint64_t number, uint32_t list);
    void Close(const List& list); // and gives it to the queue

    ID3D12Device* m_device = nullptr;
    ID3D12CommandQueue* m_queue = nullptr;
    ID3D12Fence* m_fence = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_left;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_leftUploads;
    std::byte* m_leftMemory = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Fence> m_pictureFence;
    std::array<Slot, kSlots> m_slots;
    CardClock m_clock;
    std::vector<ID3D12CommandList*> m_given; // to the queue by the last Execute
};
} // namespace render
