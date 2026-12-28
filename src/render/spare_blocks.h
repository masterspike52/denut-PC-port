#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace render
{
// Blocks that are ready to use. A thread of its own makes them before they're needed, since making one can take
// milliseconds, and lets go of those that nothing has needed for a while.
template <typename Block>
class SpareBlocks
{
public:
    using Make = std::function<std::unique_ptr<Block>()>;

    SpareBlocks() = default;
    SpareBlocks(const SpareBlocks&) = delete;
    SpareBlocks& operator=(const SpareBlocks&) = delete;
    ~SpareBlocks() { Stop(); }

    void Start(Make make); // which is called on any thread
    void Stop();

    std::unique_ptr<Block> Take(); // null when there's none and none can be made
    void Give(std::unique_ptr<Block> block);

private:
    using Clock = std::chrono::steady_clock;

    struct Spare
    {
        std::unique_ptr<Block> block;
        Clock::time_point since;
    };

    static constexpr size_t kFewest = 2;
    static constexpr std::chrono::seconds kUnused{5};
    static constexpr std::chrono::seconds kAfterFailure{1};

    void Work();

    Make m_make;
    std::mutex m_mutex; // for the rest
    std::condition_variable m_wake;
    std::deque<Spare> m_spares; // the last is taken first, so that the others can go
    bool m_ends = false;
    std::thread m_thread;
};

template <typename Block>
void SpareBlocks<Block>::Start(Make make)
{
    m_make = std::move(make);
    m_thread = std::thread([this] { Work(); });
}

template <typename Block>
void SpareBlocks<Block>::Stop()
{
    if (m_thread.joinable())
    {
        {
            const std::lock_guard lock(m_mutex);
            m_ends = true;
        }
        m_wake.notify_one();
        m_thread.join();
    }
    m_spares.clear();
}

template <typename Block>
std::unique_ptr<Block> SpareBlocks<Block>::Take()
{
    std::unique_ptr<Block> block;
    bool areFew = false;
    {
        const std::lock_guard lock(m_mutex);
        if (!m_spares.empty())
        {
            block = std::move(m_spares.back().block);
            m_spares.pop_back();
        }
        areFew = m_spares.size() < kFewest;
    }
    if (areFew)
        m_wake.notify_one();
    return block ? std::move(block) : m_make();
}

template <typename Block>
void SpareBlocks<Block>::Give(std::unique_ptr<Block> block)
{
    bool areMany = false;
    {
        const std::lock_guard lock(m_mutex);
        m_spares.push_back({std::move(block), Clock::now()});
        areMany = m_spares.size() == kFewest + 1;
    }
    if (areMany)
        m_wake.notify_one();
}

template <typename Block>
void SpareBlocks<Block>::Work()
{
    std::unique_lock lock(m_mutex);
    while (!m_ends)
    {
        if (m_spares.size() < kFewest)
        {
            lock.unlock();
            std::unique_ptr<Block> block = m_make();
            lock.lock();
            if (block)
                m_spares.push_front({std::move(block), Clock::now()});
            else
                m_wake.wait_for(lock, kAfterFailure);
        }
        else if (m_spares.size() == kFewest)
        {
            m_wake.wait(lock);
        }
        else if (const Clock::time_point end = m_spares.front().since + kUnused; Clock::now() < end)
        {
            m_wake.wait_until(lock, end);
        }
        else
        {
            std::unique_ptr<Block> unused = std::move(m_spares.front().block);
            m_spares.pop_front();
            lock.unlock();
            unused.reset();
            lock.lock();
        }
    }
}
} // namespace render
