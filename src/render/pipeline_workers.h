#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include "platform/platform.h"
#include "render/backend.h"

// Threads that make a backend's pipelines, since the driver takes long over some. In between they give it pixel shaders
// that it hasn't had yet, for it to have those ready once they're drawn with.
namespace render
{
// Another thread may be making it until ready is set; it doesn't change after that.
template <typename Object>
struct Pipeline
{
    Object object{}; // none when it can't be made
    std::atomic<bool> ready{false};
};

// A Job has copies of all that its pipeline is made from, the shaders in its code by their stage.
template <typename Object, typename Job>
class PipelineWorkers
{
public:
    using Code = std::span<const uint8_t>;

    PipelineWorkers() = default;
    PipelineWorkers(const PipelineWorkers&) = delete;
    PipelineWorkers& operator=(const PipelineWorkers&) = delete;
    ~PipelineWorkers() { Stop(); }

    // Both are called on any thread, and on several at once.
    void Init(std::function<Object(const Job&)> make, std::function<void(Code)> warm);
    void Stop();

    // A new pipeline comes with its job, or none when it can't be made. isReplaceable says that something else draws the
    // same until it's there. Returns whether it's ready, which it always is after having waited.
    bool Get(Pipeline<Object>& pipeline, bool isNew, std::optional<Job> job, bool isReplaceable, bool waits);
    void WaitFor(Pipeline<Object>& pipeline);

    // See Backend's WarmPixelShaders, HurryPixelShader and SetLoads.
    bool IsWarming() const { return !m_pixels.empty(); }
    void Warm(std::span<const Code> pixels, uint32_t firstCount);
    void Hurry(Code pixel, bool isSure);
    void SetLoads(bool loads);

private:
    struct Queued
    {
        Pipeline<Object>* pipeline;
        Job job;
        bool isReplaceable;
        size_t pixel; // its shader's PixelKey
    };

    static constexpr uint32_t kMostThreads = 8;
    static constexpr uint32_t kMostWarmersInGame = 2; // of those, for the shaders that aren't needed soon
    static constexpr uint32_t kMostWorkersInGame = 3; // and for all that something else can be drawn with until then

    static size_t PixelKey(Code pixel); // 0 for none

    // All with m_mutex held.
    void Queue(Queued queued);
    void WaitFor(Pipeline<Object>& pipeline, std::unique_lock<std::mutex>& lock);
    void StartThreads();
    bool HasRoom(uint32_t most) const;
    bool IsBeingMade(size_t pixel) const;
    typename std::deque<Queued>::const_iterator NextJob() const; // the end when none can be made now
    bool CanWarm() const;
    Code NextToWarm(); // empty when all that are left have been before

    void Work();

    std::function<Object(const Job&)> m_make;
    std::function<void(Code)> m_warm;

    std::mutex m_mutex;
    std::condition_variable m_queued;
    std::condition_variable m_ready;
    std::deque<Queued> m_jobs;
    std::vector<std::thread> m_threads;
    bool m_ends = false;
    std::vector<Code> m_pixels;
    size_t m_first = 0; // of them, at full speed
    size_t m_next = 0;
    uint32_t m_warming = 0;
    uint32_t m_replacing = 0;        // threads on a pipeline that something stands in for
    std::atomic<bool> m_loads{true}; // a loading screen shows, so the threads can have all they want
    std::deque<Code> m_hurried[2];   // the sure ones, then the others
    std::unordered_set<const uint8_t*> m_warmed; // or in m_hurried, by where their code is

    // The driver makes the same one again on each thread that asks for it before it has it, however long it takes.
    std::vector<size_t> m_newPixels;         // that a thread has it make for the first time
    std::unordered_set<size_t> m_knownPixels; // that it has
};

template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::Init(std::function<Object(const Job&)> make, std::function<void(Code)> warm)
{
    m_make = std::move(make);
    m_warm = std::move(warm);
}

template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::Stop()
{
    {
        const std::lock_guard lock(m_mutex);
        m_ends = true;
    }
    m_queued.notify_all();
    for (std::thread& thread : m_threads)
        thread.join();
    m_threads.clear();
}

template <typename Object, typename Job>
bool PipelineWorkers<Object, Job>::Get(Pipeline<Object>& pipeline, bool isNew, std::optional<Job> job,
                                       bool isReplaceable, bool waits)
{
    std::unique_lock lock(m_mutex);
    if (isNew && job)
    {
        const size_t pixel = PixelKey(job->code[static_cast<size_t>(Stage::Pixel)]);
        Queue({&pipeline, std::move(*job), isReplaceable, pixel});
    }
    else if (isNew)
        pipeline.ready = true;
    if (waits)
        WaitFor(pipeline, lock);
    return pipeline.ready;
}

template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::WaitFor(Pipeline<Object>& pipeline)
{
    std::unique_lock lock(m_mutex);
    WaitFor(pipeline, lock);
}

// Those that nothing can be drawn without come first: the loading screen waits for them.
template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::Queue(Queued queued)
{
    const auto place = queued.isReplaceable ? m_jobs.end()
                                            : std::find_if(m_jobs.begin(), m_jobs.end(),
                                                           [](const Queued& other) { return other.isReplaceable; });
    m_jobs.insert(place, std::move(queued));
    StartThreads();
    m_queued.notify_one();
}

// Two processors are left for the game's thread and the graphics API's.
template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::StartThreads()
{
    if (!m_threads.empty())
        return;
    const uint32_t count = std::clamp(std::max(std::thread::hardware_concurrency(), 3u) - 2, 1u, kMostThreads);
    for (uint32_t i = 0; i < count; ++i)
    {
        m_threads.emplace_back(
            [this]
            {
                platform::SetCurrentThreadPriority(-1);
                Work();
            });
    }
}

template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::Warm(std::span<const Code> pixels, uint32_t firstCount)
{
    const std::lock_guard lock(m_mutex);
    m_pixels.assign(pixels.begin(), pixels.end());
    m_first = firstCount;
    m_next = 0;
    StartThreads();
    m_queued.notify_all();
}

template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::Hurry(Code pixel, bool isSure)
{
    {
        const std::lock_guard lock(m_mutex);
        if (pixel.empty() || !m_warmed.insert(pixel.data()).second)
            return;
        m_hurried[isSure ? 0 : 1].push_back(pixel);
    }
    m_queued.notify_one();
}

template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::SetLoads(bool loads)
{
    if (m_loads == loads)
        return;
    {
        const std::lock_guard lock(m_mutex);
        m_loads = loads;
    }
    m_queued.notify_all();
}

// The start and the length tell the shaders apart well enough: at worst one waits for another.
template <typename Object, typename Job>
size_t PipelineWorkers<Object, Job>::PixelKey(Code pixel)
{
    constexpr size_t kStart = 1024;
    const Code start = pixel.first(std::min(pixel.size(), kStart));
    const std::string_view text(reinterpret_cast<const char*>(start.data()), start.size());
    return pixel.empty() ? 0 : std::hash<std::string_view>()(text) ^ pixel.size();
}

template <typename Object, typename Job>
bool PipelineWorkers<Object, Job>::HasRoom(uint32_t most) const
{
    return m_replacing + m_warming < most;
}

template <typename Object, typename Job>
bool PipelineWorkers<Object, Job>::IsBeingMade(size_t pixel) const
{
    return std::find(m_newPixels.begin(), m_newPixels.end(), pixel) != m_newPixels.end();
}

template <typename Object, typename Job>
auto PipelineWorkers<Object, Job>::NextJob() const -> typename std::deque<Queued>::const_iterator
{
    const bool takesAll = m_loads || HasRoom(kMostWorkersInGame);
    return std::find_if(m_jobs.begin(), m_jobs.end(), [&](const Queued& queued)
                        { return (takesAll || !queued.isReplaceable) && !IsBeingMade(queued.pixel); });
}

template <typename Object, typename Job>
bool PipelineWorkers<Object, Job>::CanWarm() const
{
    if (m_pixels.empty())
        return false; // there's no vertex shader for them yet
    if (m_next < m_first)
        return true;
    if (!m_hurried[0].empty() || !m_hurried[1].empty())
        return m_loads || HasRoom(kMostWorkersInGame);
    return m_next < m_pixels.size() && HasRoom(kMostWarmersInGame);
}

template <typename Object, typename Job>
typename PipelineWorkers<Object, Job>::Code PipelineWorkers<Object, Job>::NextToWarm()
{
    for (std::deque<Code>& hurried : m_hurried)
    {
        if (hurried.empty())
            continue;
        const Code next = hurried.front();
        hurried.pop_front();
        return next;
    }
    while (m_next < m_pixels.size())
    {
        const Code next = m_pixels[m_next++];
        if (m_warmed.insert(next.data()).second)
            return next;
    }
    return {};
}

// Makes it here when no thread has got to it yet.
template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::WaitFor(Pipeline<Object>& pipeline, std::unique_lock<std::mutex>& lock)
{
    const auto found = std::find_if(m_jobs.begin(), m_jobs.end(),
                                    [&](const Queued& queued) { return queued.pipeline == &pipeline; });
    if (found == m_jobs.end())
    {
        m_ready.wait(lock, [&] { return pipeline.ready.load(); });
        return;
    }
    const Queued queued = std::move(*found);
    m_jobs.erase(found);
    lock.unlock();
    Object made = m_make(queued.job);
    lock.lock();
    pipeline.object = std::move(made);
    pipeline.ready = true;
}

template <typename Object, typename Job>
void PipelineWorkers<Object, Job>::Work()
{
    std::unique_lock lock(m_mutex);
    const auto withLockOff = [&](size_t pixel, const auto& make)
    {
        const bool isNew = pixel && !m_knownPixels.contains(pixel);
        if (isNew)
            m_newPixels.push_back(pixel);
        lock.unlock();
        make();
        lock.lock();
        if (!isNew)
            return;
        std::erase(m_newPixels, pixel);
        m_knownPixels.insert(pixel);
    };
    for (;;)
    {
        m_queued.wait(lock, [&] { return m_ends || NextJob() != m_jobs.end() || CanWarm(); });
        if (m_ends)
            return;
        const auto next = NextJob();
        if (next == m_jobs.end())
        {
            const Code pixel = NextToWarm();
            const size_t key = PixelKey(pixel);
            if (pixel.empty() || IsBeingMade(key))
                continue;
            ++m_warming;
            withLockOff(key, [&] { m_warm(pixel); });
            --m_warming;
            continue;
        }
        const Queued queued = std::move(m_jobs[static_cast<size_t>(next - m_jobs.begin())]);
        m_jobs.erase(next);
        m_replacing += queued.isReplaceable;
        Object made{};
        withLockOff(queued.pixel, [&] { made = m_make(queued.job); });
        m_replacing -= queued.isReplaceable;
        queued.pipeline->object = std::move(made);
        queued.pipeline->ready = true;
        m_ready.notify_all();
    }
}
} // namespace render
