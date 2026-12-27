#pragma once

#include <cstdint>

// How long the processor works on a frame, without what its threads spend waiting.
namespace render
{
// Each frame goes through these one after the other while they're on different ones, so the busiest sets the pace.
enum class FrameThread : uint32_t
{
    Game,
    Draw,
    Backend,
};
constexpr uint32_t kFrameThreads = 3;

void CountWork(FrameThread thread); // the calling thread's, from here on

// While there's one of these, the calling thread only waits.
class Waiting
{
public:
    Waiting();
    ~Waiting();
    Waiting(const Waiting&) = delete;
    Waiting& operator=(const Waiting&) = delete;
};

double TakeMostWork(); // what the busiest did since the last call, in milliseconds; one thread's alone
} // namespace render
