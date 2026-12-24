#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace render
{
// Threads that help the caller with work that comes in numbered parts.
class Helpers
{
public:
    using Work = std::function<void(uint32_t part, uint32_t worker)>;

    explicit Helpers(uint32_t count);
    Helpers(const Helpers&) = delete;
    Helpers& operator=(const Helpers&) = delete;
    ~Helpers();

    uint32_t WorkerCount() const { return static_cast<uint32_t>(m_threads.size()) + 1; } // the caller is worker 0

    // Calls work for each part, begun in order, and returns when all are done. From one thread at a time.
    void Run(uint32_t parts, const Work& work);

private:
    void DoParts(uint32_t worker);
    void Help(uint32_t worker);

    std::atomic<uint32_t> m_next{0};
    std::atomic<uint32_t> m_helping{0}; // changed with m_mutex held, like m_run
    std::atomic<uint64_t> m_run{0};     // counts the calls of Run

    std::mutex m_mutex; // for the rest
    std::condition_variable m_began;
    std::condition_variable m_ended;
    const Work* m_work = nullptr; // null when there's nothing to join in
    uint32_t m_parts = 0;
    bool m_ends = false;

    std::vector<std::thread> m_threads;
};
} // namespace render
