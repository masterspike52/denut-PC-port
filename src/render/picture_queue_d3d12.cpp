#include "render/picture_queue_d3d12.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>

#include "platform/platform.h"

namespace render
{
namespace
{
constexpr size_t kPicturesAhead = 2; // that the GPU has, so that it never waits for the next
constexpr uint32_t kConstantBytes = 256;
constexpr int64_t kLongestWaysPerSecond = 10; // from one picture to the next; nothing moves smoothly over a longer one
constexpr int64_t kDelayTakenBack = 16;       // the part of what's too much of it, with each frame
constexpr int64_t kCostTaken = 8;             // the part of a new measurement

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
    const D3D12_RESOURCE_STATES state =
        heap == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COMMON;
    Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
    device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&buffer));
    return buffer;
}
} // namespace

bool PictureQueue::Start(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Fence* fence)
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
    m_event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_event)
        return false;
    std::fill(std::begin(m_costs), std::end(m_costs), platform::QueryFrequency() / 500);
    m_thread = std::thread([this] { Work(); });
    return true;
}

void PictureQueue::Stop()
{
    if (m_thread.joinable())
    {
        m_ends = true;
        ::SetEvent(m_event);
        m_thread.join();
    }
    if (m_event)
        ::CloseHandle(std::exchange(m_event, nullptr));
}

void PictureQueue::Add(QueueStep step)
{
    {
        const std::lock_guard lock(m_mutex);
        if (step.frame)
            m_wholeAt.push_back(platform::QueryCounter());
        m_steps.push_back(std::move(step));
    }
    ::SetEvent(m_event);
}

void PictureQueue::Hurry(uint64_t value)
{
    uint64_t before = m_hurried.load();
    while (before < value && !m_hurried.compare_exchange_weak(before, value))
    {
    }
    ::SetEvent(m_event);
}

void PictureQueue::Work()
{
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    for (;;)
    {
        NoteFinished();
        if (m_held && m_hurried > m_signalled)
            Release();
        if (std::optional<QueueStep> step = Take())
            Give(*step);
        else if (m_ends)
            return;
        else if (!ShowAgain())
        {
            if (!m_flights.empty())
                m_pictureFence->SetEventOnCompletion(m_flights.front().number, m_event);
            ::WaitForSingleObject(m_event, INFINITE);
        }
    }
}

// While there's more to show, the next frame waits until it's whole and what's shown has got to where its picture is.
std::optional<QueueStep> PictureQueue::Take()
{
    const std::lock_guard lock(m_mutex);
    if (m_steps.empty())
        return std::nullopt;
    if (m_showsAgain && m_lastLeft > 0.0f && m_hurried <= m_signalled && !m_ends)
    {
        if (m_wholeAt.empty() || (m_wholeAt.size() == 1 && LeftAt(NextAt(kAgain)) > 0.0f))
            return std::nullopt;
    }
    std::optional<QueueStep> step = std::move(m_steps.front());
    m_steps.pop_front();
    if (step->frame)
        m_wholeAt.pop_front();
    return step;
}

void PictureQueue::Give(QueueStep& step)
{
    if (m_showsAgain)
        Release();
    if (step.beginsPicture)
        BeginPicture(step.time);
    if (step.ahead)
        Execute({step.ahead});
    if (!step.lists.empty())
    {
        Execute(step.lists);
        if (m_isInPicture)
            m_picture.push_back({{std::move(step.lists), std::move(step.twins)}});
    }
    if (step.value)
    {
        if (m_isInPicture)
            m_held = step.value;
        else
            Signal(step.value);
        if (m_held && m_hurried > m_signalled)
            Release();
    }
    if (step.frame)
    {
        m_frame = std::move(step.frame);
        m_showsAgain = std::exchange(m_isInPicture, false) && !m_isSpoiled;
        Show(m_showsAgain ? kFirst : kOther);
        m_turn = 1;
    }
}

void PictureQueue::Release()
{
    if (m_held)
        Signal(std::exchange(m_held, 0));
    m_isSpoiled = true;
    m_showsAgain = false;
}

void PictureQueue::Execute(const std::vector<ID3D12CommandList*>& lists)
{
    m_queue->ExecuteCommandLists(static_cast<UINT>(lists.size()), lists.data());
}

void PictureQueue::Signal(uint64_t value)
{
    m_queue->Signal(m_fence, value);
    m_signalled = std::max(m_signalled, value);
}

// The one list has what comes ahead of the picture, and the other what comes after it.
ID3D12GraphicsCommandList* PictureQueue::Open(uint32_t list)
{
    Slot& slot = m_slots[(m_number + 1) % kSlots];
    if (slot.number != m_number + 1)
    {
        if (m_pictureFence->GetCompletedValue() < slot.number)
            m_pictureFence->SetEventOnCompletion(slot.number, nullptr); // which waits
        slot.number = m_number + 1;
        slot.allocator->Reset();
    }
    slot.lists[list]->Reset(slot.allocator.Get(), nullptr);
    return slot.lists[list].Get();
}

void PictureQueue::Close(uint32_t list)
{
    ID3D12GraphicsCommandList* const closed = m_slots[(m_number + 1) % kSlots].lists[list].Get();
    if (SUCCEEDED(closed->Close()))
        Execute({closed});
}

void PictureQueue::SetLeft(ID3D12GraphicsCommandList* list, float left)
{
    const uint64_t offset = (m_number + 1) % kSlots * kConstantBytes;
    std::memcpy(m_leftMemory + offset, &left, sizeof(left));
    list->CopyBufferRegion(m_left.Get(), 0, m_leftUploads.Get(), offset, kConstantBytes);
    m_lastLeft = left;
}

// The delay is what it takes for the next picture to be there when what's shown gets to this one. How long a frame has
// been held back doesn't count, or the delay could only grow, and the game would wait for it.
void PictureQueue::BeginPicture(int64_t time)
{
    m_picture.clear();
    m_isInPicture = true;
    m_isSpoiled = false;
    m_from = std::exchange(m_to, time);

    int64_t came = platform::QueryCounter();
    {
        const std::lock_guard lock(m_mutex);
        if (!m_wholeAt.empty())
            came = m_wholeAt.front();
    }
    const int64_t late = came + m_costs[kAgain] * static_cast<int64_t>(kPicturesAhead) + m_costs[kFirst] - m_from;
    const int64_t at = NextAt(kFirst);
    if (late > m_delay)
        m_delay = std::min(late, platform::QueryFrequency() / kLongestWaysPerSecond);
    else
        m_delay -= (m_delay - late) / kDelayTakenBack;
    SetLeft(Open(0), LeftAt(at));
    Close(0);
}

bool PictureQueue::ShowAgain()
{
    if (!m_showsAgain || m_lastLeft <= 0.0f || m_flights.size() >= kPicturesAhead)
        return false;

    ID3D12GraphicsCommandList* const list = Open(0);
    const PictureLoop& loop = m_frame->loop;
    AddBarriers(list, loop.before);
    for (const PictureLoop::Copy& copy : loop.copies)
        list->CopyResource(copy.to, copy.from);
    AddBarriers(list, loop.after);
    SetLeft(list, std::min(LeftAt(NextAt(kAgain)), m_lastLeft));
    Close(0);
    for (const PictureStep& step : m_picture)
        Execute(step.lists[m_turn]);
    m_turn ^= 1;
    Show(kAgain);
    return true;
}

void PictureQueue::Show(Kind kind)
{
    const ShownFrame& frame = *m_frame;
    Microsoft::WRL::ComPtr<ID3D12Resource> window;
    if (SUCCEEDED(frame.swapChain->GetBuffer(frame.swapChain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&window))))
    {
        ID3D12GraphicsCommandList* const list = Open(1);
        AddBarriers(list, {Change(window.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST)});
        list->CopyResource(window.Get(), frame.image);
        AddBarriers(list, {Change(window.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT)});
        Close(1);
    }
    m_expected = NextAt(kind);
    m_queue->Signal(m_pictureFence.Get(), ++m_number);
    m_flights.push_back({m_number, kind, platform::QueryCounter()});
    frame.swapChain->Present(frame.syncInterval, frame.flags);
    m_shownCount.fetch_add(1, std::memory_order_relaxed);
}

// Only what finishes on its own says how long it took.
void PictureQueue::NoteFinished()
{
    const uint64_t done = m_pictureFence->GetCompletedValue();
    if (m_flights.empty() || m_flights.front().number > done)
        return;
    const int64_t now = platform::QueryCounter();
    const Flight first = m_flights.front();
    m_flights.pop_front();
    if (m_flights.empty() || m_flights.front().number > done)
    {
        const int64_t took = now - std::max(first.begun, m_finishedAt);
        m_costs[first.kind] += (took - m_costs[first.kind]) / kCostTaken;
    }
    while (!m_flights.empty() && m_flights.front().number <= done)
        m_flights.pop_front();
    m_finishedAt = now;
    m_expected = now;
    for (const Flight& flight : m_flights)
        m_expected += m_costs[flight.kind];
}

int64_t PictureQueue::NextAt(Kind kind) const
{
    return std::max(platform::QueryCounter(), m_expected) + m_costs[kind];
}

float PictureQueue::LeftAt(int64_t at) const
{
    const int64_t way = m_to - m_from;
    if (way <= 0 || way > platform::QueryFrequency() / kLongestWaysPerSecond)
        return 0.0f;
    const int64_t gone = at - m_delay - m_from;
    return 1.0f - std::clamp(static_cast<float>(gone) / static_cast<float>(way), 0.0f, 1.0f);
}
} // namespace render
