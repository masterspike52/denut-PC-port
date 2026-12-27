#include "render/picture_device_d3d12.h"

#include <cstring>
#include <utility>

#include "platform/platform.h"
#include "render/picture_rate.h"

namespace render
{
namespace
{
constexpr uint32_t kConstantBytes = 256;

D3D12_RESOURCE_BARRIER Change(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}

void AddBarriers(ID3D12GraphicsCommandList* list, const std::vector<D3D12_RESOURCE_BARRIER>& barriers)
{
    if (!barriers.empty())
        list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
}

Microsoft::WRL::ComPtr<ID3D12Resource> MakeBuffer(ID3D12Device* device, D3D12_HEAP_TYPE heap, uint64_t size)
{
    D3D12_HEAP_PROPERTIES properties = {};
    properties.Type = heap;
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    const D3D12_RESOURCE_STATES state = heap == D3D12_HEAP_TYPE_UPLOAD     ? D3D12_RESOURCE_STATE_GENERIC_READ
                                        : heap == D3D12_HEAP_TYPE_READBACK ? D3D12_RESOURCE_STATE_COPY_DEST
                                                                           : D3D12_RESOURCE_STATE_COMMON;
    Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
    device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&buffer));
    return buffer;
}

thread_local ListClock* t_clock = nullptr; // of the list that this thread records
} // namespace

std::unique_ptr<ListClockD3D12> ListClockD3D12::Make(ID3D12Device* device)
{
    auto clock = std::make_unique<ListClockD3D12>();
    D3D12_QUERY_HEAP_DESC desc = {};
    desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    desc.Count = kMostTimes;
    clock->m_results = MakeBuffer(device, D3D12_HEAP_TYPE_READBACK, kMostTimes * sizeof(uint64_t));
    void* memory = nullptr;
    if (!clock->m_results || FAILED(clock->m_results->Map(0, nullptr, &memory)) ||
        FAILED(device->CreateQueryHeap(&desc, IID_PPV_ARGS(&clock->m_queries))))
        return nullptr;
    clock->m_times = static_cast<const uint64_t*>(memory);
    return clock;
}

void ListClockD3D12::OpenList(ID3D12GraphicsCommandList* list)
{
    m_list = list;
    Open();
}

void ListClockD3D12::End(uint32_t count)
{
    m_list->ResolveQueryData(m_queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, count, m_results.Get(), 0);
}

bool ListClockD3D12::Read(std::span<uint64_t> times) const
{
    std::memcpy(times.data(), m_times, times.size_bytes());
    return true;
}

void NoteDraws(bool areDraws)
{
    if (t_clock)
        areDraws ? t_clock->BeginDraws() : t_clock->EndDraws();
}

bool PictureDeviceD3D12::Lists::Record(const PictureDeviceD3D12& device,
                                       const std::vector<CommandStream<Recording>>& streams, bool hasTwin)
{
    const HRESULT result = m_allocator ? m_allocator->Reset()
                                       : device.m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                                                 IID_PPV_ARGS(&m_allocator));
    if (FAILED(result))
        return false;
    for (uint32_t i = 0; i < (hasTwin ? 2u : 1u); ++i)
    {
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>& list = m_lists[i];
        const HRESULT opened =
            list ? list->Reset(m_allocator.Get(), nullptr)
                 : device.m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_allocator.Get(), nullptr,
                                                      IID_PPV_ARGS(&list));
        if (FAILED(opened))
            return false;
        m_recorded[i] = device.WithClock(list.Get(), m_clocks[i]);
        t_clock = m_recorded[i].clock;
        for (const CommandStream<Recording>& stream : streams)
            stream.Play(list.Get());
        if (ListClock* const clock = std::exchange(t_clock, nullptr))
            clock->Close();
        if (FAILED(list->Close()))
            return false;
    }
    return true;
}

PictureDeviceD3D12::List PictureDeviceD3D12::WithClock(ID3D12GraphicsCommandList* list,
                                                       std::unique_ptr<ListClockD3D12>& clock) const
{
    if (!m_clock.IsOn())
        return {list};
    if (!clock)
        clock = ListClockD3D12::Make(m_device);
    if (clock)
        clock->OpenList(list);
    return {list, clock.get()};
}

bool PictureDeviceD3D12::Start(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Fence* fence)
{
    m_device = device;
    m_queue = queue;
    m_fence = fence;
    m_left = MakeBuffer(device, D3D12_HEAP_TYPE_DEFAULT, kConstantBytes);
    m_leftUploads = MakeBuffer(device, D3D12_HEAP_TYPE_UPLOAD, uint64_t{kConstantBytes} * kSlots);
    void* memory = nullptr;
    if (!m_left || !m_leftUploads || FAILED(m_leftUploads->Map(0, nullptr, &memory)) ||
        FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_pictureFence))))
        return false;
    m_leftMemory = static_cast<std::byte*>(memory);
    std::memset(m_leftMemory, 0, size_t{kConstantBytes} * kSlots);
    for (Slot& slot : m_slots)
    {
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator))))
            return false;
        for (Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>& list : slot.lists)
        {
            if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.allocator.Get(), nullptr,
                                                 IID_PPV_ARGS(&list))) ||
                FAILED(list->Close()))
                return false;
        }
    }
    UINT64 ticksPerSecond = 0;
    if (SUCCEEDED(queue->GetTimestampFrequency(&ticksPerSecond)) && ticksPerSecond)
        m_clock.Start(1000.0 / static_cast<double>(ticksPerSecond));
    return true;
}

// Buffers are back in the common state between two calls, which the lists count on, so nothing is held back.
void PictureDeviceD3D12::Execute(const std::vector<List>& lists, bool /*hasMore*/)
{
    m_given.clear();
    for (const List& list : lists)
    {
        m_given.push_back(list.list);
        m_clock.AddRun(list.clock);
    }
    m_queue->ExecuteCommandLists(static_cast<UINT>(m_given.size()), m_given.data());
}

// The one list has what comes ahead of the picture, and the other what comes after it.
PictureDeviceD3D12::List PictureDeviceD3D12::Open(uint64_t number, uint32_t list)
{
    Slot& slot = m_slots[number % kSlots];
    if (slot.number != number)
    {
        if (DonePicture() < slot.number)
            WaitForPicture(slot.number);
        slot.number = number;
        slot.allocator->Reset();
    }
    slot.lists[list]->Reset(slot.allocator.Get(), nullptr);
    return WithClock(slot.lists[list].Get(), slot.clocks[list]);
}

void PictureDeviceD3D12::Close(const List& list)
{
    if (list.clock)
        list.clock->Close();
    if (SUCCEEDED(list.list->Close()))
        Execute({list}, false);
}

void PictureDeviceD3D12::BeginPicture(uint64_t number, const Frame* again, float left)
{
    const List opened = Open(number, 0);
    ID3D12GraphicsCommandList* const list = opened.list;
    if (again)
    {
        AddBarriers(list, again->loop.before);
        for (const Loop::Copy& copy : again->loop.copies)
            list->CopyResource(copy.to, copy.from);
        AddBarriers(list, again->loop.after);
    }
    const uint64_t offset = number % kSlots * kConstantBytes;
    std::memcpy(m_leftMemory + offset, &left, sizeof(left));
    list->CopyBufferRegion(m_left.Get(), 0, m_leftUploads.Get(), offset, kConstantBytes);
    Close(opened);
}

void PictureDeviceD3D12::CopyToWindow(uint64_t number, const Frame& frame)
{
    Microsoft::WRL::ComPtr<ID3D12Resource> window;
    if (FAILED(frame.swapChain->GetBuffer(frame.swapChain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&window))))
        return;
    const List opened = Open(number, 1);
    ID3D12GraphicsCommandList* const list = opened.list;
    AddBarriers(list, {Change(window.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST)});
    list->CopyResource(window.Get(), frame.image);
    AddBarriers(list, {Change(window.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT)});
    Close(opened);
}

bool PictureDeviceD3D12::Present(const Frame& frame, uint32_t syncInterval)
{
    const int64_t given = platform::QueryCounter();
    frame.swapChain->Present(syncInterval, frame.flags);
    return (platform::QueryCounter() - given) * kFullWaitsPerSecond > platform::QueryFrequency();
}

uint32_t PictureDeviceD3D12::MostKept(const Frame& frame) const
{
    const D3D12_RESOURCE_DESC desc = frame.image->GetDesc();
    return MostKeptPictures(static_cast<uint32_t>(desc.Width), desc.Height);
}

std::unique_ptr<PictureDeviceD3D12::Kept> PictureDeviceD3D12::MakeKept(const Frame& frame) const
{
    auto kept = std::make_unique<Kept>();
    D3D12_HEAP_PROPERTIES properties = {};
    properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc = frame.image->GetDesc();
    desc.Flags = D3D12_RESOURCE_FLAG_NONE;
    if (FAILED(m_device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr,
                                                 IID_PPV_ARGS(&kept->image))) ||
        FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&kept->allocator))) ||
        FAILED(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, kept->allocator.Get(), nullptr,
                                           IID_PPV_ARGS(&kept->list))) ||
        FAILED(kept->list->Close()))
        return nullptr;
    return kept;
}

PictureDeviceD3D12::Frame PictureDeviceD3D12::Keep(Kept& kept, const Frame& frame)
{
    ID3D12GraphicsCommandList* const list = kept.list.Get();
    ID3D12Resource* const image = kept.image.Get();
    kept.allocator->Reset();
    list->Reset(kept.allocator.Get(), nullptr);
    AddBarriers(list, {Change(image, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST)});
    list->CopyResource(image, frame.image);
    AddBarriers(list, {Change(image, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE)});
    Close({list});
    Frame shown = frame;
    shown.image = image;
    return shown;
}
} // namespace render
