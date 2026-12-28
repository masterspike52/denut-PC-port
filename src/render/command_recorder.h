#pragma once

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "render/command_stream.h"
#include "render/picture_queue.h"

// The graphics API's commands are noted down and then recorded on threads of their own, since the graphics driver takes
// most of that time. The queue gets everything in the order it was asked for.
namespace render
{
// Besides what PictureQueue needs, the device has a type Recording, which the commands are called with, and a type Lists:
// two lists and the memory for them, with Record(device, streams, hasTwin), First and Twin. DoneValue is the fence's.
template <typename Device>
class CommandRecorder
{
public:
    using Commands = CommandStream<typename Device::Recording>;
    using Frame = typename Device::Frame;

    CommandRecorder() = default;
    CommandRecorder(const CommandRecorder&) = delete;
    CommandRecorder& operator=(const CommandRecorder&) = delete;
    ~CommandRecorder() { Stop(); }

    bool Start(Device& device, std::function<void()> willShow); // see PictureQueue
    void Stop(); // once everything has been given to the queue
    bool IsStarted() const { return !m_threads.empty(); }
    const PictureQueue<Device>& Pictures() const { return m_pictures; }

    // Where to note down the next commands, until any other call here. What they point at has to stay until the fence
    // value of their Submit.
    Commands& Next() { return m_part->streams.back(); }
    void Append(Commands& commands); // takes what's in it and leaves it empty

    // The same for what runs once before all else of the next Submit, however often that is run.
    Commands& Ahead();

    // Lets a thread start on what was added so far. The rest goes to another command list, which has nothing set yet.
    void EndPart();

    void Submit(uint64_t value); // all that was added since the last one, in one go, and then signals the fence
    void Signal(uint64_t value);
    void Hurry(uint64_t value) { m_pictures.Hurry(value); }

    // What's submitted from here up to the next Present may be run several times. It shows things as they were at that
    // time, by platform::QueryCounter.
    void BeginPicture(int64_t time);
    void Present(Frame frame);
    void DropLater(); // the frames that were to be shown later

private:
    struct Step;

    // Commands for one list.
    struct Part
    {
        std::vector<Commands> streams{1}; // never none
        Step* step = nullptr;
        typename Device::Lists lists;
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
        QueueStep<Device> queued;
    };

    static constexpr uint32_t kProcessorsPerThread = 3;
    static constexpr uint32_t kMostThreads = 3;

    Commands TakeStream();
    std::unique_ptr<Part> TakePart(); // with m_mutex held, like HandOver
    void Queue(QueueStep<Device> step);
    void Queue(std::unique_ptr<Step> step);
    void HandOver();
    void Work();

    Device* m_device = nullptr;
    PictureQueue<Device> m_pictures;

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
    std::vector<Commands> m_streams;          // empty ones, for their memory
    bool m_ends = false;

    std::vector<std::thread> m_threads;
};

template <typename Device>
bool CommandRecorder<Device>::Start(Device& device, std::function<void()> willShow)
{
    if (!m_pictures.Start(device, std::move(willShow)))
        return false;
    m_device = &device;
    m_part = std::make_unique<Part>();
    m_step = std::make_unique<Step>();
    const uint32_t count = std::clamp(std::thread::hardware_concurrency() / kProcessorsPerThread, 1u, kMostThreads);
    for (uint32_t i = 0; i < count; ++i)
        m_threads.emplace_back([this] { Work(); });
    return true;
}

template <typename Device>
void CommandRecorder<Device>::Stop()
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

template <typename Device>
typename CommandRecorder<Device>::Commands CommandRecorder<Device>::TakeStream()
{
    const std::lock_guard lock(m_mutex);
    if (m_streams.empty())
        return {};
    Commands stream = std::move(m_streams.back());
    m_streams.pop_back();
    return stream;
}

template <typename Device>
void CommandRecorder<Device>::Append(Commands& commands)
{
    if (commands.IsEmpty())
        return;
    std::vector<Commands>& streams = m_part->streams;
    if (!streams.back().IsEmpty())
        streams.push_back(TakeStream());
    std::swap(streams.back(), commands);
    streams.push_back(TakeStream());
}

template <typename Device>
std::unique_ptr<typename CommandRecorder<Device>::Part> CommandRecorder<Device>::TakePart()
{
    if (m_used.empty() || m_device->DoneValue() < m_used.front()->value)
        return std::make_unique<Part>();
    std::unique_ptr<Part> part = std::move(m_used.front());
    m_used.pop_front();
    part->step = nullptr;
    part->isWhole = false;
    return part;
}

template <typename Device>
typename CommandRecorder<Device>::Commands& CommandRecorder<Device>::Ahead()
{
    if (!m_ahead)
    {
        const std::lock_guard lock(m_mutex);
        m_ahead = TakePart();
        m_ahead->hasTwin = false;
    }
    return m_ahead->streams.back();
}

template <typename Device>
void CommandRecorder<Device>::EndPart()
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

template <typename Device>
void CommandRecorder<Device>::Queue(std::unique_ptr<Step> step)
{
    const std::lock_guard lock(m_mutex);
    m_steps.push_back(std::move(step));
    HandOver();
}

template <typename Device>
void CommandRecorder<Device>::Queue(QueueStep<Device> step)
{
    auto queued = std::make_unique<Step>();
    queued->queued = std::move(step);
    Queue(std::move(queued));
}

template <typename Device>
void CommandRecorder<Device>::Submit(uint64_t value)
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

template <typename Device>
void CommandRecorder<Device>::Signal(uint64_t value)
{
    QueueStep<Device> step;
    step.value = value;
    Queue(std::move(step));
}

template <typename Device>
void CommandRecorder<Device>::BeginPicture(int64_t time)
{
    QueueStep<Device> step;
    step.beginsPicture = true;
    step.time = time;
    Queue(std::move(step));
    m_isInPicture = true;
}

template <typename Device>
void CommandRecorder<Device>::Present(Frame frame)
{
    QueueStep<Device> step;
    step.frame = std::move(frame);
    Queue(std::move(step));
    m_isInPicture = false;
}

template <typename Device>
void CommandRecorder<Device>::DropLater()
{
    QueueStep<Device> step;
    step.dropsLater = true;
    Queue(std::move(step));
}

// Gives the queue all that's ready.
template <typename Device>
void CommandRecorder<Device>::HandOver()
{
    while (!m_steps.empty() && !m_steps.front()->unrecorded)
    {
        const std::unique_ptr<Step> step = std::move(m_steps.front());
        m_steps.pop_front();
        if (step->ahead)
        {
            if (step->ahead->isWhole)
                step->queued.ahead.push_back(step->ahead->lists.First());
            step->ahead->value = step->queued.value;
            m_used.push_back(std::move(step->ahead));
        }
        for (std::unique_ptr<Part>& part : step->parts)
        {
            if (part->isWhole)
            {
                step->queued.lists.push_back(part->lists.First());
                if (part->hasTwin)
                    step->queued.twins.push_back(part->lists.Twin());
            }
            part->value = step->queued.value;
            m_used.push_back(std::move(part));
        }
        m_pictures.Add(std::move(step->queued));
    }
}

template <typename Device>
void CommandRecorder<Device>::Work()
{
    platform::SetCurrentThreadPriority(platform::kGamePriority);
    std::unique_lock lock(m_mutex);
    for (;;)
    {
        m_wake.wait(lock, [&] { return m_ends || !m_unrecorded.empty(); });
        if (m_unrecorded.empty())
            return;
        Part& part = *m_unrecorded.front();
        m_unrecorded.pop_front();
        lock.unlock();
        part.isWhole = part.lists.Record(*m_device, part.streams, part.hasTwin);
        for (Commands& stream : part.streams)
            stream.Clear();
        lock.lock();
        std::move(part.streams.begin() + 1, part.streams.end(), std::back_inserter(m_streams));
        part.streams.resize(1);
        --part.step->unrecorded;
        HandOver();
    }
}
} // namespace render
