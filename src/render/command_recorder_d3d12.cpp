#include "render/command_recorder_d3d12.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>

namespace render
{
namespace
{
constexpr size_t kStreamBytes = 64 << 10;
constexpr uint32_t kProcessorsPerThread = 3;
constexpr uint32_t kMostThreads = 3;
} // namespace

void CommandStream::Grow(size_t size)
{
    const size_t grown = std::max({kStreamBytes, 2 * m_size, m_used + size});
    auto memory = std::make_unique_for_overwrite<std::byte[]>(grown);
    if (m_used)
        std::memcpy(memory.get(), m_memory.get(), m_used);
    m_memory = std::move(memory);
    m_size = grown;
}

void CommandStream::Play(ID3D12GraphicsCommandList* list) const
{
    for (size_t at = 0; at < m_used;)
    {
        std::byte* const start = m_memory.get() + at;
        const Header header = *std::launder(reinterpret_cast<const Header*>(start));
        header.play(list, start);
        at += header.size;
    }
}

bool CommandRecorder::Start(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Fence* fence)
{
    if (!m_pictures.Start(device, queue, fence))
        return false;
    m_device = device;
    m_fence = fence;
    m_part = std::make_unique<Part>();
    m_step = std::make_unique<Step>();
    const uint32_t count = std::clamp(std::thread::hardware_concurrency() / kProcessorsPerThread, 1u, kMostThreads);
    for (uint32_t i = 0; i < count; ++i)
        m_threads.emplace_back([this] { Work(); });
    return true;
}

void CommandRecorder::Stop()
{
    {
        const std::lock_guard lock(m_mutex);
        m_ends = true;
    }
    m_wake.notify_all();
    for (std::thread& thread : m_threads)
        thread.join();
    m_threads.clear();
    m_pictures.Stop();
}

CommandStream CommandRecorder::TakeStream()
{
    const std::lock_guard lock(m_mutex);
    if (m_streams.empty())
        return {};
    CommandStream stream = std::move(m_streams.back());
    m_streams.pop_back();
    return stream;
}

void CommandRecorder::Append(CommandStream& commands)
{
    if (commands.IsEmpty())
        return;
    std::vector<CommandStream>& streams = m_part->streams;
    if (!streams.back().IsEmpty())
        streams.push_back(TakeStream());
    std::swap(streams.back(), commands);
    streams.push_back(TakeStream());
}

std::unique_ptr<CommandRecorder::Part> CommandRecorder::TakePart()
{
    if (m_used.empty() || m_fence->GetCompletedValue() < m_used.front()->value)
        return std::make_unique<Part>();
    std::unique_ptr<Part> part = std::move(m_used.front());
    m_used.pop_front();
    part->step = nullptr;
    part->isWhole = false;
    return part;
}

CommandStream& CommandRecorder::Ahead()
{
    if (!m_ahead)
    {
        const std::lock_guard lock(m_mutex);
        m_ahead = TakePart();
        m_ahead->hasTwin = false;
    }
    return m_ahead->streams.back();
}

void CommandRecorder::EndPart()
{
    if (m_part->streams.size() == 1 && m_part->streams.back().IsEmpty())
        return;
    {
        const std::lock_guard lock(m_mutex);
        m_part->step = m_step.get();
        m_part->hasTwin = m_isInPicture;
        ++m_step->unrecorded;
        m_unrecorded.push_back(m_part.get());
        m_step->parts.push_back(std::move(m_part));
        m_part = TakePart();
    }
    m_wake.notify_one();
}

void CommandRecorder::Queue(std::unique_ptr<Step> step)
{
    const std::lock_guard lock(m_mutex);
    m_steps.push_back(std::move(step));
    HandOver();
}

void CommandRecorder::Queue(QueueStep step)
{
    auto queued = std::make_unique<Step>();
    queued->queued = std::move(step);
    Queue(std::move(queued));
}

void CommandRecorder::Submit(uint64_t value)
{
    EndPart();
    if (m_ahead)
    {
        {
            const std::lock_guard lock(m_mutex);
            m_ahead->step = m_step.get();
            ++m_step->unrecorded;
            m_unrecorded.push_back(m_ahead.get());
            m_step->ahead = std::move(m_ahead);
        }
        m_wake.notify_one();
    }
    m_step->queued.value = value;
    Queue(std::exchange(m_step, std::make_unique<Step>()));
}

void CommandRecorder::Signal(uint64_t value)
{
    QueueStep step;
    step.value = value;
    Queue(std::move(step));
}

void CommandRecorder::BeginPicture(int64_t time)
{
    QueueStep step;
    step.beginsPicture = true;
    step.time = time;
    Queue(std::move(step));
    m_isInPicture = true;
}

void CommandRecorder::Present(ShownFrame frame)
{
    QueueStep step;
    step.frame = std::move(frame);
    Queue(std::move(step));
    m_isInPicture = false;
}

// Gives the queue all that's ready.
void CommandRecorder::HandOver()
{
    while (!m_steps.empty() && !m_steps.front()->unrecorded)
    {
        const std::unique_ptr<Step> step = std::move(m_steps.front());
        m_steps.pop_front();
        if (step->ahead)
        {
            if (step->ahead->isWhole)
                step->queued.ahead = step->ahead->list.Get();
            step->ahead->value = step->queued.value;
            m_used.push_back(std::move(step->ahead));
        }
        for (std::unique_ptr<Part>& part : step->parts)
        {
            if (part->isWhole)
            {
                step->queued.lists.push_back(part->list.Get());
                if (part->hasTwin)
                    step->queued.twins.push_back(part->twin.Get());
            }
            part->value = step->queued.value;
            m_used.push_back(std::move(part));
        }
        m_pictures.Add(std::move(step->queued));
    }
}

bool CommandRecorder::Record(Part& part, Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>& list) const
{
    const HRESULT result = list ? list->Reset(part.allocator.Get(), nullptr)
                                : m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, part.allocator.Get(),
                                                              nullptr, IID_PPV_ARGS(&list));
    if (FAILED(result))
        return false;
    for (const CommandStream& stream : part.streams)
        stream.Play(list.Get());
    return SUCCEEDED(list->Close());
}

void CommandRecorder::Record(Part& part) const
{
    const HRESULT result = part.allocator ? part.allocator->Reset()
                                          : m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                                             IID_PPV_ARGS(&part.allocator));
    part.isWhole = SUCCEEDED(result) && Record(part, part.list) && (!part.hasTwin || Record(part, part.twin));
}

void CommandRecorder::Work()
{
    std::unique_lock lock(m_mutex);
    for (;;)
    {
        m_wake.wait(lock, [&] { return m_ends || !m_unrecorded.empty(); });
        if (m_unrecorded.empty())
            return;
        Part& part = *m_unrecorded.front();
        m_unrecorded.pop_front();
        lock.unlock();
        Record(part);
        for (CommandStream& stream : part.streams)
            stream.Clear();
        lock.lock();
        std::move(part.streams.begin() + 1, part.streams.end(), std::back_inserter(m_streams));
        part.streams.resize(1);
        --part.step->unrecorded;
        HandOver();
    }
}
} // namespace render
