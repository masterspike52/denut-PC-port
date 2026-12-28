#include "assets/asset_data.h"

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "platform/platform.h"

namespace assets
{
namespace
{
constexpr size_t kLeastBytes = 8192; // a smaller block may not have a whole page
constexpr size_t kMostBetween = 255; // of zeros between two parts, to align the second

struct Block
{
    size_t size;
    std::shared_ptr<const AssetRestorer> restore;
    std::map<size_t, size_t> givenUp; // the parts' sizes by where they are; none are neighbours
    uint32_t uses = 0;
    bool isKept = false;
};

struct CopyJob
{
    uintptr_t data;
    std::function<void(const AssetCopy&)> use;
};

// Never destroyed, as its thread runs until the process ends.
struct Data
{
    std::mutex mutex; // also held to restore a block, which is rare
    std::map<uintptr_t, Block> blocks;

    std::mutex jobMutex;
    std::condition_variable wake;
    std::deque<CopyJob> jobs;
    bool isStarted = false;
};

Data& TheData()
{
    static Data& data = *new Data;
    return data;
}

using Found = std::map<uintptr_t, Block>::iterator;

// With the mutex held; the end when it's other memory.
Found FindBlock(Data& data, uintptr_t address)
{
    Found found = data.blocks.upper_bound(address);
    if (found == data.blocks.begin())
        return data.blocks.end();
    --found;
    return address - found->first < found->second.size ? found : data.blocks.end();
}

std::unique_ptr<uint8_t[]> MakeCopy(const AssetRestorer& restore, size_t size)
{
    auto bytes = std::make_unique_for_overwrite<uint8_t[]>(size);
    if (!restore({bytes.get(), size}))
        bytes.reset();
    return bytes;
}

bool Restore(uintptr_t start, Block& block)
{
    if (block.givenUp.empty())
        return true;
    const std::unique_ptr<uint8_t[]> bytes = MakeCopy(*block.restore, block.size);
    if (!bytes)
        return false;
    for (const auto& [from, size] : block.givenUp)
        std::memcpy(reinterpret_cast<uint8_t*>(start) + from, bytes.get() + from, size);
    block.givenUp.clear();
    return true;
}

bool IsGivenUp(const Block& block, size_t at)
{
    const auto after = block.givenUp.upper_bound(at);
    return after != block.givenUp.begin() && at - std::prev(after)->first < std::prev(after)->second;
}

// Whether there's nothing but padding from one part to the next, which reads as zeros too once its page is empty.
bool IsPadding(const uint8_t* from, const uint8_t* to)
{
    return to <= from || (static_cast<size_t>(to - from) <= kMostBetween &&
                          std::all_of(from, to, [](uint8_t byte) { return byte == 0; }));
}

// Neighbours become one part, since small ones only have whole pages together.
void GiveUp(uint8_t* start, std::map<size_t, size_t>& parts, size_t at, size_t size)
{
#ifdef __APPLE__
    constexpr size_t kPageBytes = 16384; // on Apple's own processors
#else
    constexpr size_t kPageBytes = 4096;
#endif
    constexpr size_t kReach = kPageBytes; // that a page has of the neighbours at most
    size_t from = at;
    size_t to = at + size;
    auto next = parts.upper_bound(from);
    if (next != parts.begin())
    {
        const auto before = std::prev(next);
        const size_t end = before->first + before->second;
        if (IsPadding(start + end, start + from))
        {
            from = before->first;
            to = std::max(to, end);
            parts.erase(before);
        }
    }
    while (next != parts.end() && IsPadding(start + to, start + next->first))
    {
        to = std::max(to, next->first + next->second);
        next = parts.erase(next);
    }
    parts[from] = to - from;
    from = std::max(from, at - std::min(at, kReach));
    to = std::min(to, at + size + kReach);
    platform::EmptyPages(start + from, to - from);
}

// A model's meshes are mostly asked for in the same picture, so those jobs that a copy is good for go first.
void MakeCopies()
{
    Data& data = TheData();
    std::shared_ptr<const AssetRestorer> copied;
    std::unique_ptr<uint8_t[]> bytes;
    uintptr_t copiedFrom = 0;
    size_t copiedSize = 0;
    for (;;)
    {
        CopyJob job;
        {
            std::unique_lock lock(data.jobMutex);
            if (data.jobs.empty())
            {
                copied.reset();
                bytes.reset();
                data.wake.wait(lock, [&] { return !data.jobs.empty(); });
            }
            auto next = std::find_if(data.jobs.begin(), data.jobs.end(),
                                     [&](const CopyJob& each) { return each.data - copiedFrom < copiedSize; });
            if (next == data.jobs.end())
                next = data.jobs.begin();
            job = std::move(*next);
            data.jobs.erase(next);
        }
        AssetCopy copy;
        std::shared_ptr<const AssetRestorer> restore;
        size_t size = 0;
        {
            const std::lock_guard lock(data.mutex);
            if (const Found found = FindBlock(data, job.data); found != data.blocks.end())
            {
                copy.block = found->first;
                restore = found->second.restore;
                size = found->second.size;
            }
        }
        if (restore && restore != copied)
        {
            bytes = MakeCopy(*restore, size);
            copied = restore;
            copiedFrom = copy.block;
            copiedSize = size;
        }
        if (restore && bytes)
            copy.bytes = {bytes.get(), size};
        job.use(copy);
    }
}
} // namespace

void AssetData_Add(void* block, size_t size, AssetRestorer restore)
{
    if (size < kLeastBytes)
        return;
    Data& data = TheData();
    const std::lock_guard lock(data.mutex);
    data.blocks[reinterpret_cast<uintptr_t>(block)] = {size, std::make_shared<const AssetRestorer>(std::move(restore)),
                                                       {}};
}

void AssetData_Remove(const void* block)
{
    Data& data = TheData();
    const std::lock_guard lock(data.mutex);
    data.blocks.erase(reinterpret_cast<uintptr_t>(block));
}

bool AssetData_GiveUp(const void* start, size_t size)
{
    if (!start || !size)
        return false;
    Data& data = TheData();
    const std::lock_guard lock(data.mutex);
    const auto address = reinterpret_cast<uintptr_t>(start);
    const Found found = FindBlock(data, address);
    if (found == data.blocks.end())
        return false;
    Block& block = found->second;
    const size_t from = address - found->first;
    if (block.isKept || block.uses || size > block.size - from)
        return false;
    if (!IsGivenUp(block, from) || !IsGivenUp(block, from + size - 1))
        GiveUp(reinterpret_cast<uint8_t*>(found->first), block.givenUp, from, size);
    return true;
}

void AssetData_Keep(const void* start)
{
    Data& data = TheData();
    const std::lock_guard lock(data.mutex);
    const Found found = FindBlock(data, reinterpret_cast<uintptr_t>(start));
    if (found == data.blocks.end() || found->second.isKept)
        return;
    found->second.isKept = true;
    Restore(found->first, found->second);
}

AssetDataUse::AssetDataUse(const void* start, bool restores)
{
    Data& data = TheData();
    const std::lock_guard lock(data.mutex);
    const Found found = FindBlock(data, reinterpret_cast<uintptr_t>(start));
    if (found == data.blocks.end())
        return;
    m_isThere = !IsGivenUp(found->second, reinterpret_cast<uintptr_t>(start) - found->first) ||
                (restores && Restore(found->first, found->second));
    if (!m_isThere)
        return;
    m_block = found->first;
    ++found->second.uses;
}

AssetDataUse::~AssetDataUse()
{
    if (!m_block)
        return;
    Data& data = TheData();
    const std::lock_guard lock(data.mutex);
    if (const auto found = data.blocks.find(m_block); found != data.blocks.end() && found->second.uses)
        --found->second.uses;
}

void AssetData_Copy(const void* start, std::function<void(const AssetCopy& copy)> use)
{
    Data& data = TheData();
    {
        const std::lock_guard lock(data.jobMutex);
        data.jobs.push_back({reinterpret_cast<uintptr_t>(start), std::move(use)});
        if (!std::exchange(data.isStarted, true))
            std::thread(MakeCopies).detach();
    }
    data.wake.notify_one();
}
} // namespace assets
