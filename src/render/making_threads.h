#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "platform/platform.h"

// The threads that make pipelines, so that none of them is kept from a processor for long while it does.
namespace render
{
// Nvidia's driver frees what a thread has queued for its pipeline once 17 more pictures are shown, even when the thread
// has yet to use it. That crashes, so one that isn't done by then goes ahead of all others.
class MakingThreads
{
    struct Entry;

public:
    MakingThreads() = default;
    MakingThreads(const MakingThreads&) = delete;
    MakingThreads& operator=(const MakingThreads&) = delete;
    ~MakingThreads()
    {
        for (size_t i = 0; i < m_count; ++i)
            platform::CloseGameThread(m_entries[i].thread);
    }

    // The calling thread makes a pipeline for as long as it's there.
    class Making
    {
    public:
        explicit Making(MakingThreads& threads) : m_entry(threads.Own())
        {
            if (m_entry)
                m_entry->since = threads.m_picture.load();
        }
        Making(const Making&) = delete;
        Making& operator=(const Making&) = delete;
        ~Making()
        {
            if (!m_entry)
                return;
            m_entry->since = 0;
            if (m_entry->isAhead.exchange(false))
                platform::SetCurrentThreadPriority(m_entry->priority);
        }

    private:
        Entry* m_entry;
    };

    // Before each picture is shown, on the thread that shows them.
    void NotePicture()
    {
        const uint64_t picture = ++m_picture;
        const size_t count = m_count.load(std::memory_order_acquire);
        for (size_t i = 0; i < count; ++i)
        {
            Entry& entry = m_entries[i];
            const uint64_t since = entry.since;
            if (!since || picture - since < kMostPictures || entry.isAhead)
                continue;
            // In this order: when the thread is done in between, it takes its own priority back after the next one.
            platform::SetThreadPriority(entry.thread, platform::kGamePriority + 1);
            entry.isAhead = true;
        }
    }

private:
    struct Entry
    {
        uint32_t id = 0;
        void* thread = nullptr;
        int32_t priority = 0;           // its own
        std::atomic<uint64_t> since{0}; // the picture it began at, or 0 when it makes none
        std::atomic<bool> isAhead{false};
    };

    static constexpr uint64_t kMostPictures = 8; // which leaves as many for the rest of its way
    static constexpr size_t kMostThreads = 32;

    Entry* Own() // or null when there are too many
    {
        const uint32_t id = platform::CurrentThreadId();
        const std::lock_guard lock(m_mutex);
        const size_t count = m_count;
        for (size_t i = 0; i < count; ++i)
        {
            if (m_entries[i].id == id)
                return &m_entries[i];
        }
        if (count == kMostThreads)
            return nullptr;
        Entry& entry = m_entries[count];
        entry.id = id;
        entry.thread = platform::DuplicateCurrentThread();
        entry.priority = platform::CurrentThreadPriority();
        m_count.store(count + 1, std::memory_order_release);
        return &entry;
    }

    std::mutex m_mutex; // for new entries
    std::array<Entry, kMostThreads> m_entries;
    std::atomic<size_t> m_count{0};
    std::atomic<uint64_t> m_picture{1};
};
} // namespace render
