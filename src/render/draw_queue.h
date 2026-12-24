#pragma once

#include <cstdint>
#include <functional>

// A thread that does the drawing in the order it's asked for, while the game goes on: it's to the game what the Xbox's
// GPU was. Swap keeps it at most a frame behind.
namespace render
{
using Job = std::function<void()>;

// Before this, jobs are done by whoever posts them. between is called on the thread, ahead of each job and after some.
void StartDrawThread(void (*between)());

// Any thread can call these. Jobs are numbered from 1 on in their order; one that's done at once is number 0.
uint64_t PostJob(Job job);
uint64_t LastJob();  // the last posted
uint64_t DoneJobs(); // it and all before it are done, and no longer have what they held

// The draw thread itself doesn't wait, as what comes before is done.
void WaitForJob(uint64_t job);
void WaitForDraws(); // all posted so far
void RunJob(const Job& job); // posts it and waits for it
} // namespace render
