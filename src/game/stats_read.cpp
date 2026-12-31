#include "game/stats_read.h"

#include <cmath>
#include <cstring>

#include "core/io/io_command.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"

namespace
{
constexpr uint32_t kTitleId = 0x4D5307ED;
constexpr uint32_t kSpecsPerCall = 14;
constexpr float kChunkScale = 1.0f / 14.0f; // 0.071428575
constexpr uint32_t kInsufficientBuffer = 122; // ERROR_INSUFFICIENT_BUFFER
constexpr uint32_t kMaxColumns = 64;
constexpr int32_t kRunning = 1;
constexpr int32_t kDone = 2;
constexpr int32_t kFailed = 3;

int32_t ChunkCount(uint32_t specs)
{
    return static_cast<int32_t>(static_cast<float>(std::ceil(static_cast<float>(specs) * kChunkScale)));
}

uint32_t ChunkSpecs(uint32_t specs, int32_t chunk, int32_t chunks)
{
    return chunk == chunks - 1 ? specs - chunk * kSpecsPerCall : kSpecsPerCall;
}
} // namespace

StatsReadTask::StatsReadTask() : titleId(kTitleId), allocate(Mem_DefaultAlloc), deallocate(Mem_DefaultFree)
{
}

// 0x826C4AC8
// 0x826C4A70, the deleting destructor: this, then Mem_Free.
StatsReadTask::~StatsReadTask()
{
    StatsReadTask::FreeResults();
    if (specList)
    {
        deallocate(specList);
        specList = nullptr;
    }
}

// 0x826C4C08. Once the running call finishes, starts the next chunk or reports how it ended.
void StatsReadTask::Update()
{
    if (state != kRunning || overlapped.state == kIoPending)
        return;
    bool again = false;
    if (XGetOverlappedResult(&overlapped, nullptr, false) != 0)
    {
        state = kFailed;
        error = XGetOverlappedExtendedError(&overlapped);
    }
    else if (++currentChunk >= chunkCount)
    {
        state = kDone;
    }
    else
    {
        again = true;
    }
    if (again)
        StartChunk();
    else if (onFinished)
        onFinished(this, finishedContext, state == kDone);
}

// 0x826C4E30
void StatsReadTask::Reset()
{
    FreeResults();
    FreeSpecs();
    specCount = 0;
    specCapacity = 0;
    state = 0;
    chunkCount = 0;
    onFinished = nullptr;
    finishedContext = 0;
    currentChunk = 0;
    overlapped = XOverlapped{};
}

// 0x826C4CF0
void StatsReadTask::AllocateResults(uint32_t size, uint32_t chunk)
{
    results[chunk] = static_cast<XUserStatsReadResults*>(allocate(size));
    std::memset(results[chunk], 0, size);
}

// 0x826C4D40
void StatsReadTask::FreeResults()
{
    if (results)
    {
        for (uint32_t i = 0; i < chunkCount; ++i)
        {
            if (results[i])
            {
                deallocate(results[i]);
                results[i] = nullptr;
            }
        }
        deallocate(results);
        results = nullptr;
    }
    if (resultSizes)
    {
        deallocate(resultSizes);
        resultSizes = nullptr;
    }
}

// 0x826C4DE8
void StatsReadTask::FreeSpecs()
{
    if (specList)
    {
        deallocate(specList);
        specList = nullptr;
    }
}

// 0x826C4FE0
StatsReadByXuids::StatsReadByXuids()
{
    StatsReadTask::Reset();
    xuidCount = 0;
    std::memset(xuids, 0, sizeof(xuids));
}

// 0x826C5078, the deleting destructor.
StatsReadByXuids::~StatsReadByXuids() = default;

// 0x826C5120. Sizes each chunk's results, then starts the first chunk's read.
void StatsReadByXuids::Start(StatsTaskCallback callback, int32_t context)
{
    const int32_t chunks = ChunkCount(specCount);
    for (int32_t chunk = 0; chunk < chunks; ++chunk)
    {
        uint32_t size = 0;
        const uint32_t result = XUserReadStats(titleId, xuidCount, xuids, ChunkSpecs(specCount, chunk, chunks),
                                                     specList + chunk * kSpecsPerCall, &size, nullptr, nullptr);
        if (result != kInsufficientBuffer)
        {
            error = result;
            state = kFailed;
            if (callback)
                callback(this, context, false);
            return;
        }
        resultSizes[chunk] = size;
        AllocateResults(size, chunk);
    }
    onFinished = callback;
    finishedContext = context;
    state = kRunning;
    StartChunk();
}

// 0x826C50D8
void StatsReadByXuids::Reset()
{
    StatsReadTask::Reset();
    xuidCount = 0;
    std::memset(xuids, 0, sizeof(xuids));
}

// 0x826C5280. Starts the running chunk's read; a call that doesn't pend fails the task.
void StatsReadByXuids::StartChunk()
{
    overlapped = XOverlapped{};
    int32_t specs = static_cast<int32_t>(specCount - currentChunk * kSpecsPerCall);
    if (specs > static_cast<int32_t>(kSpecsPerCall))
        specs = kSpecsPerCall;
    const uint32_t result = XUserReadStats(titleId, xuidCount, xuids, static_cast<uint32_t>(specs),
                                                 specList + currentChunk * kSpecsPerCall, &resultSizes[currentChunk], results[currentChunk], &overlapped);
    if (result != kIoPending)
    {
        error = result;
        FreeResults();
        state = kFailed;
        if (onFinished)
            onFinished(this, finishedContext, false);
    }
}

StatsEnumerateTask::StatsEnumerateTask() = default;

// 0x826C53B8
// 0x826C5360, the deleting destructor.
StatsEnumerateTask::~StatsEnumerateTask()
{
    if (enumerators)
    {
        deallocate(enumerators);
        enumerators = nullptr;
    }
}

// 0x826C5418
void StatsEnumerateTask::Reset()
{
    StatsReadTask::Reset();
    if (enumerators)
    {
        deallocate(enumerators);
        enumerators = nullptr;
    }
    rowCount = 0;
}

// 0x826C5680. Enumerates the running chunk; a call that doesn't pend fails the task.
void StatsEnumerateTask::StartChunk()
{
    overlapped = XOverlapped{};
    const uint32_t result = XamEnumerate(enumerators[currentChunk], results[currentChunk], resultSizes[currentChunk], nullptr, &overlapped);
    if (result != kIoPending)
    {
        error = result;
        FreeResults();
        state = kFailed;
        if (onFinished)
            onFinished(this, finishedContext, false);
    }
}

StatsReadAroundXuid::StatsReadAroundXuid()
{
    StatsEnumerateTask::Reset();
    xuid = 0;
}

// 0x826C5470, the deleting destructor.
StatsReadAroundXuid::~StatsReadAroundXuid() = default;

// 0x826C5508. Makes each chunk's enumerator and sizes its results, then starts the first chunk.
void StatsReadAroundXuid::Start(StatsTaskCallback callback, int32_t context)
{
    const int32_t chunks = ChunkCount(specCount);
    enumerators = static_cast<void**>(allocate(sizeof(*enumerators) * chunkCount));
    std::memset(enumerators, 0, sizeof(*enumerators) * chunkCount);
    for (int32_t chunk = 0; chunk < chunks; ++chunk)
    {
        uint32_t size = 0;
        const uint32_t result = XUserCreateStatsEnumeratorByXuid(titleId, xuid, rowCount, ChunkSpecs(specCount, chunk, chunks),
                                                         specList + chunk * kSpecsPerCall, &size, &enumerators[chunk]);
        if (result != 0)
        {
            error = result;
            state = kFailed;
            if (callback)
                callback(this, context, false);
            return;
        }
        resultSizes[chunk] = size;
        AllocateResults(size, chunk);
    }
    onFinished = callback;
    finishedContext = context;
    state = kRunning;
    StartChunk();
}

// 0x826C54D0
void StatsReadAroundXuid::Reset()
{
    StatsEnumerateTask::Reset();
    xuid = 0;
}

StatsReadFromRank::StatsReadFromRank()
{
    StatsEnumerateTask::Reset();
    startRank = 0;
}

// 0x826C5738, the deleting destructor.
StatsReadFromRank::~StatsReadFromRank() = default;

// 0x826C57D0. Makes each chunk's enumerator and sizes its results, then starts the first chunk.
void StatsReadFromRank::Start(StatsTaskCallback callback, int32_t context)
{
    const int32_t chunks = ChunkCount(specCount);
    enumerators = static_cast<void**>(allocate(sizeof(*enumerators) * chunkCount));
    std::memset(enumerators, 0, sizeof(*enumerators) * chunkCount);
    for (int32_t chunk = 0; chunk < chunks; ++chunk)
    {
        uint32_t size = 0;
        const uint32_t result = XUserCreateStatsEnumeratorByRank(titleId, startRank, rowCount, ChunkSpecs(specCount, chunk, chunks),
                                                         specList + chunk * kSpecsPerCall, &size, &enumerators[chunk]);
        if (result != 0)
        {
            error = result;
            state = kFailed;
            if (callback)
                callback(this, context, false);
            return;
        }
        resultSizes[chunk] = size;
        AllocateResults(size, chunk);
    }
    onFinished = callback;
    finishedContext = context;
    state = kRunning;
    StartChunk();
}

// 0x826C5798
void StatsReadFromRank::Reset()
{
    StatsEnumerateTask::Reset();
    startRank = 0;
}

// 0x826C4B20. Allocates room for capacity specs and the chunks they make.
void StatsReadTask_AllocateSpecs(StatsReadTask* task, uint32_t capacity)
{
    task->specCapacity = capacity;
    task->chunkCount = static_cast<uint32_t>(ChunkCount(capacity));
    task->specList = static_cast<XUserStatsSpec*>(task->allocate(sizeof(XUserStatsSpec) * capacity));
    std::memset(task->specList, 0, sizeof(XUserStatsSpec) * capacity);
    task->results = static_cast<XUserStatsReadResults**>(task->allocate(sizeof(*task->results) * task->chunkCount));
    std::memset(task->results, 0, sizeof(*task->results) * task->chunkCount);
    task->resultSizes = static_cast<uint32_t*>(task->allocate(sizeof(*task->resultSizes) * task->chunkCount));
    std::memset(task->resultSizes, 0, sizeof(*task->resultSizes) * task->chunkCount);
}

// 0x826C4F60. The first chunk's view with this id, or null.
const XUserStatsView* StatsReadTask_FindView(const StatsReadTask* task, uint32_t viewId)
{
    for (uint32_t chunk = 0; chunk < task->chunkCount; ++chunk)
    {
        const XUserStatsReadResults* results = task->results[chunk];
        for (uint32_t i = 0; i < results->viewCount; ++i)
        {
            if (results->views[i].viewId == viewId)
                return &results->views[i];
        }
    }
    return nullptr;
}

// 0x826C4EB0. The value of a column of a row of a view, or null.
const XUserData* StatsReadTask_FindColumnValue(const StatsReadTask* task, uint32_t viewId, uint32_t row,
                                                  uint16_t columnId)
{
    const XUserStatsView* view = StatsReadTask_FindView(task, viewId);
    if (!view || row >= view->rowCount)
        return nullptr;
    const XUserStatsRow& entry = view->rows[row];
    for (uint32_t i = 0; i < entry.columnCount; ++i)
    {
        if (entry.columns[i].columnId == columnId)
            return &entry.columns[i].columnValue;
    }
    return nullptr;
}
