#include "render/helpers.h"

#include "platform/platform.h"
#include "render/spin.h"

namespace render
{
Helpers::Helpers(uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        m_threads.emplace_back([this, i] { Help(i + 1); });
}

Helpers::~Helpers()
{
    {
        const std::lock_guard lock(m_mutex);
        m_ends = true;
        ++m_run;
    }
    m_began.notify_all();
    for (std::thread& thread : m_threads)
        thread.join();
}

void Helpers::DoParts(uint32_t worker)
{
    for (uint32_t part = m_next++; part < m_parts; part = m_next++)
        (*m_work)(part, worker);
}

void Helpers::Run(uint32_t parts, const Work& work)
{
    {
        const std::lock_guard lock(m_mutex);
        m_work = &work;
        m_parts = parts;
        m_next = 0;
        ++m_run;
    }
    if (parts > 1)
        m_began.notify_all();
    DoParts(0);

    // Every part has begun, so only those who are at one still matter.
    SpinUntil([&] { return !m_helping; });
    std::unique_lock lock(m_mutex);
    m_ended.wait(lock, [&] { return !m_helping; });
    m_work = nullptr;
}

void Helpers::Help(uint32_t worker)
{
    platform::SetCurrentThreadPriority(platform::kGamePriority);
    uint64_t seen = 0;
    for (;;)
    {
        SpinUntil([&] { return m_run != seen; });
        {
            std::unique_lock lock(m_mutex);
            m_began.wait(lock, [&] { return m_ends || (m_work && m_run != seen); });
            if (m_ends)
                return;
            seen = m_run;
            ++m_helping;
        }
        DoParts(worker);
        {
            const std::lock_guard lock(m_mutex);
            --m_helping;
        }
        m_ended.notify_one();
    }
}
} // namespace render
