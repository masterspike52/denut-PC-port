#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>

namespace install
{
enum class Step : uint32_t
{
    Disc,
    TitleUpdate,
    Dlc,
    Convert,
    Pack,
    Count,
};

// How far a job is. The job's threads write this, and the window reads it and may stop the job.
class Monitor
{
public:
    void Begin(Step step_, uint64_t total_)
    {
        total = 0;
        done = 0;
        step = step_;
        total = total_;
    }
    void Add(uint64_t count) { done += count; }
    void SetFile(std::string name)
    {
        const std::lock_guard guard(lock);
        file = std::move(name);
    }
    // For something that went wrong without ending the job.
    void Report(std::string problem)
    {
        std::fprintf(stderr, "%s\n", problem.c_str());
        const std::lock_guard guard(lock);
        if (!problems++)
            firstProblem = std::move(problem);
    }
    void Stop() { isStopping = true; }

    Step Current() const { return step; }
    uint64_t Done() const { return done; }
    uint64_t Total() const { return total; }
    bool IsStopping() const { return isStopping; }
    std::string File() const
    {
        const std::lock_guard guard(lock);
        return file;
    }
    uint32_t Problems(std::string* first = nullptr) const
    {
        const std::lock_guard guard(lock);
        if (first)
            *first = firstProblem;
        return problems;
    }

private:
    std::atomic<Step> step = Step::Disc;
    std::atomic<uint64_t> done = 0;
    std::atomic<uint64_t> total = 0;
    std::atomic<bool> isStopping = false;

    mutable std::mutex lock; // of the rest
    std::string file;
    std::string firstProblem;
    uint32_t problems = 0;
};
} // namespace install
