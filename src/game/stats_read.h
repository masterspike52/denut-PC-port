#pragma once

#include <cstddef>
#include <cstdint>

#include "core/memory.h"
#include "game/achievements.h"

// XUSER_STATS_SPEC, 136 bytes: a view and up to 64 of its columns.
struct XUserStatsSpec
{
    uint32_t viewId;        // 0x00, the view id
    uint32_t columnCount;   // 0x04, the column count
    uint16_t columnIds[64]; // 0x08
};

// XUSER_DATA, 16 bytes on the Xbox: type is the type, 1 an int32, 2 an int64, 3 a double and 4 a string.
struct XUserData
{
    uint8_t type; // 0x00
    union
    {
        int32_t asInt32;
        int64_t asInt64;
        double asDouble;
        struct
        {
            uint32_t size; // in bytes, with the terminator
            char16_t* text;
        } asString;
    } payload; // 0x08
};

// XUSER_STATS_COLUMN, 24 bytes on the Xbox.
struct XUserStatsColumn
{
    uint16_t columnId;     // 0x00, the column id
    XUserData columnValue; // 0x08
};

// XUSER_STATS_ROW, 48 bytes on the Xbox.
struct XUserStatsRow
{
    uint64_t xuid;             // 0x00, the XUID
    uint32_t rank;             // 0x08, the rank
    int64_t rating;            // 0x10, the rating
    char gamertag[16];         // 0x18, the gamertag
    uint32_t columnCount;      // 0x28, the column count
    XUserStatsColumn* columns; // 0x2C
};

// XUSER_STATS_VIEW, 16 bytes on the Xbox.
struct XUserStatsView
{
    uint32_t viewId;     // 0x00, the view id
    uint32_t totalRows;  // 0x04, the view's total rows
    uint32_t rowCount;   // 0x08, the row count
    XUserStatsRow* rows; // 0x0C
};

// XUSER_STATS_READ_RESULTS, what one call fills.
struct XUserStatsReadResults
{
    uint32_t viewCount;    // 0x00, the view count
    XUserStatsView* views; // 0x04
};

class StatsReadTask;
using StatsTaskCallback = void (*)(StatsReadTask* task, int32_t context, bool success);

// vtable 0x82166D00: a Live stats task; its specs go out in calls of 14, each with its own results buffer.
class StatsReadTask
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    virtual ~StatsReadTask();
    virtual void Update();                                               // 0x826C4C08, polls the running call
    virtual void Start(StatsTaskCallback callback, int32_t context) = 0; // starts it
    virtual void Reset();                                               // 0x826C4E30, resets it
    virtual void AllocateResults(uint32_t size, uint32_t chunk);                  // 0x826C4CF0, allocates a chunk's results
    virtual void FreeResults();                                               // 0x826C4D40, frees the results
    virtual void FreeSpecs();                                               // 0x826C4DE8, frees the specs
    virtual void StartChunk() = 0;                                           // starts the running chunk's call

    uint32_t specCount = 0;             // 0x04, the spec count
    uint32_t specCapacity = 0;          // 0x08, the spec capacity
    uint32_t titleId;                   // 0x0C, the title id
    uint32_t currentChunk = 0;          // 0x10, the running chunk
    XUserStatsSpec* specList = nullptr; // 0x14
    XUserStatsReadResults** results = nullptr; // 0x18, each chunk's results
    uint32_t chunkCount = 0;                // 0x1C, the chunk count
    uint32_t error = 0;                     // 0x20, the error it failed with
    uint32_t* resultSizes = nullptr;        // 0x24, each chunk's results size
    XOverlapped overlapped{};               // 0x28
    int32_t state = 0;                      // 0x44, 1 while it runs, 2 when done, 3 when it failed
    void* (*allocate)(uint32_t size);       // 0x48
    void (*deallocate)(void* block);        // 0x4C
    StatsTaskCallback onFinished = nullptr; // 0x50
    int32_t finishedContext = 0;            // 0x54, onFinished's context

protected:
    StatsReadTask();
};

// vtable 0x82166D20, 904 bytes: reads the specs for up to 101 XUIDs.
class StatsReadByXuids : public StatsReadTask
{
public:
    StatsReadByXuids(); // 0x826C4FE0
    ~StatsReadByXuids() override;
    void Start(StatsTaskCallback callback, int32_t context) override; // 0x826C5120
    void Reset() override;                                            // 0x826C50D8
    void StartChunk() override;                                            // 0x826C5280

    uint32_t xuidCount = 0; // 0x58, the XUID count
    uint64_t xuids[0x65] = {}; // 0x60
};

// vtable 0x82166D40: a task that enumerates rowCount rows through one enumerator per chunk.
class StatsEnumerateTask : public StatsReadTask
{
public:
    ~StatsEnumerateTask() override; // 0x826C53B8
    void Reset() override;            // 0x826C5418
    void StartChunk() override;            // 0x826C5680

    uint32_t rowCount = 0;        // 0x58, the rows
    void** enumerators = nullptr; // 0x5C, each chunk's enumerator

protected:
    StatsEnumerateTask();
};

// vtable 0x82166D60, 104 bytes: enumerates the rows around the XUID xuid.
class StatsReadAroundXuid : public StatsEnumerateTask
{
public:
    StatsReadAroundXuid();
    ~StatsReadAroundXuid() override;
    void Start(StatsTaskCallback callback, int32_t context) override; // 0x826C5508
    void Reset() override;                                            // 0x826C54D0

    uint64_t xuid = 0; // 0x60
};

// vtable 0x82166D80, 100 bytes: enumerates the rows from the rank startRank.
class StatsReadFromRank : public StatsEnumerateTask
{
public:
    StatsReadFromRank();
    ~StatsReadFromRank() override;
    void Start(StatsTaskCallback callback, int32_t context) override; // 0x826C57D0
    void Reset() override;                                            // 0x826C5798

    uint32_t startRank = 0; // 0x60
};

void StatsReadTask_AllocateSpecs(StatsReadTask* task, uint32_t capacity); // 0x826C4B20
const XUserStatsView* StatsReadTask_FindView(const StatsReadTask* task, uint32_t viewId); // 0x826C4F60
const XUserData* StatsReadTask_FindColumnValue(const StatsReadTask* task, uint32_t viewId, uint32_t row,
                                                  uint16_t columnId); // 0x826C4EB0
