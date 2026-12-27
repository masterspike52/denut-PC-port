#include "render/card_clock.h"

#include <algorithm>
#include <array>
#include <utility>

#include "platform/window.h"

namespace render
{
void ListClock::Open()
{
    ++m_recorded;
    m_count = 0;
    m_isDrawing = false;
    Begin();
    Note(0);
    m_next = 1;
}

// There's always room left for the end of the draws and that of the list, so the last draws may have others in them.
void ListClock::BeginDraws()
{
    if (m_isDrawing || m_next + 3 > kMostTimes)
        return;
    m_isDrawing = true;
    Note(m_next++);
}

void ListClock::EndDraws()
{
    if (!m_isDrawing || m_next + 4 > kMostTimes)
        return;
    m_isDrawing = false;
    Note(m_next++);
}

void ListClock::Close()
{
    if (m_isDrawing)
        Note(m_next++);
    Note(m_next++);
    End(m_next);
    m_count = m_next;
}

bool ListClock::AddTimes(uint64_t* all, uint64_t* draws) const
{
    std::array<uint64_t, kMostTimes> times{};
    const uint32_t count = m_count;
    if (!count || !Read({times.data(), count}) || !std::is_sorted(times.begin(), times.begin() + count))
        return false;
    *all += times[count - 1] - times[0];
    for (uint32_t i = 1; i + 2 < count; i += 2)
        *draws += times[i + 1] - times[i];
    return true;
}

bool CardClock::IsOn() const
{
    return m_msPerTick > 0.0 && platform::ShowsFrameRate();
}

void CardClock::AddRun(const ListClock* clock)
{
    if (clock)
        m_runs.push_back({clock, clock->Recorded(), 0});
}

void CardClock::EndPicture(uint64_t number)
{
    for (auto run = m_runs.rbegin(); run != m_runs.rend() && !run->picture; ++run)
        run->picture = number;
}

// A list that has been recorded anew since then has lost its times.
void CardClock::NoteDone(uint64_t number)
{
    uint64_t all = 0;
    uint64_t draws = 0;
    for (; !m_runs.empty() && m_runs.front().picture && m_runs.front().picture <= number; m_runs.pop_front())
    {
        const Run& run = m_runs.front();
        if (run.clock->Recorded() == run.recorded)
            run.clock->AddTimes(&all, &draws);
    }
    if (!all)
        return;
    const std::lock_guard lock(m_mutex);
    m_all += all;
    m_draws += draws;
}

CardTimes CardClock::Take()
{
    const std::lock_guard lock(m_mutex);
    return {static_cast<double>(std::exchange(m_all, 0)) * m_msPerTick,
            static_cast<double>(std::exchange(m_draws, 0)) * m_msPerTick};
}
} // namespace render
