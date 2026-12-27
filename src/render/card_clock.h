#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <span>

#include "render/backend.h"

// How long the graphics card takes over what it's given, by the time that it notes down itself.
namespace render
{
// Has a list of commands note the time at its ends and around its draws, anew each time it's run. All but the last two
// are for the thread that records the list.
class ListClock
{
public:
    static constexpr uint32_t kMostTimes = 128;

    virtual ~ListClock() = default;

    void Open(); // ahead of all else in the list
    void BeginDraws();
    void EndDraws(); // what comes next doesn't run shaders
    void Close();

    uint32_t Recorded() const { return m_recorded; } // how often it has been

    // Adds what the last run took, in the card's ticks. False when that isn't known.
    bool AddTimes(uint64_t* all, uint64_t* draws) const;

private:
    virtual void Begin() = 0;
    virtual void Note(uint32_t index) = 0;
    virtual void End(uint32_t count) = 0;
    virtual bool Read(std::span<uint64_t> times) const = 0;

    uint32_t m_next = 0;
    bool m_isDrawing = false;
    std::atomic<uint32_t> m_count{0};
    std::atomic<uint32_t> m_recorded{0};
};

// Adds up the lists' times once their pictures are done.
class CardClock
{
public:
    void Start(double msPerTick) { m_msPerTick = msPerTick; } // it stays off without
    bool IsOn() const;                                        // so that lists are to have a clock

    // For the thread that gives the card its lists.
    void AddRun(const ListClock* clock); // or null for a list without
    void EndPicture(uint64_t number);
    void NoteDone(uint64_t number); // that picture, and all before it

    CardTimes Take(); // since the last time, on any thread

private:
    struct Run
    {
        const ListClock* clock;
        uint32_t recorded;
        uint64_t picture; // 0 until it's known
    };

    double m_msPerTick = 0.0;
    std::deque<Run> m_runs;
    std::mutex m_mutex; // for the rest
    uint64_t m_all = 0;
    uint64_t m_draws = 0;
};
} // namespace render
