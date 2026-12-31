#include "game/replay_loader.h"

#include <array>
#include <cstring>
#include <initializer_list>
#include <unordered_map>

#include "core/array.h"
#include "core/async_load.h"
#include "core/memory.h"
#include "core/zlib.h"
#include "game/engine.h"
#include "game/fixed_pool.h"
#include "game/level_script.h"
#include "game/replay_events.h"
#include "game/replay_recorder.h"

namespace
{
constexpr float kReplayVersion = 39.0f;
constexpr float kOldReplayVersion = 32.0f;
constexpr int32_t kLastType = 121;
constexpr int32_t kOldLastType = 109;
constexpr uint32_t kHeaderSize = 304;
constexpr uint32_t kOldHeaderSize = 240;
constexpr uint32_t kChunkHeaderSize = 8; // {compressed size, size}
} // namespace

// 0x82517298. The first DLC flag is allowed while g_loadedDlcCount is positive; the others never are.
int32_t Replay_ValidateHeader(const void* replay, uint32_t size)
{
    if (!replay)
        return 1;
    const auto* const header = static_cast<const ReplaySaveHeader*>(replay);
    const float version = header->version;
    if (!header->hasReplayData)
        return 5;
    if (version != kReplayVersion && version != kOldReplayVersion)
        return 6;
    const int32_t last = version > kOldReplayVersion ? kLastType : kOldLastType;
    if (header->sizesChecksum != Replay_CalcSizesChecksumUpTo(last))
        return 6;
    for (int32_t i = 0; i < 16; ++i)
    {
        if (version > kOldReplayVersion && header->needsDlc[i] && (i || g_loadedDlcCount <= 0))
            return 4;
    }
    return Replay_LoadRecords(nullptr, nullptr, replay, size, last, true) ? 0 : 2;
}

// 0x82519660. Chunks follow the header back to back; a chunk running past the end fails. Without checkOnly the
// lists' records are fixed up once all are in.
bool Replay_LoadRecords(FixedPool* pool, ReplayRecordList** lists, const void* replay, uint32_t size,
                            int32_t typeLimit, bool checkOnly)
{
    const auto* const base = static_cast<const uint8_t*>(replay);
    const float version = static_cast<const ReplaySaveHeader*>(replay)->version;
    const uint8_t* chunk = base + (version > kOldReplayVersion ? kHeaderSize : kOldHeaderSize);
    const uint8_t* const end = base + size;
    float timeBase = -1.0f;
    if (chunk + kChunkHeaderSize < end)
    {
        while (true)
        {
            uint32_t header[2];
            std::memcpy(header, chunk, sizeof(header));
            const uint8_t* const next = chunk + header[0];
            if (next > end || !Replay_LoadChunk(pool, lists, chunk, static_cast<uint32_t>(end - chunk), &timeBase,
                                                      typeLimit, checkOnly))
                return false;
            chunk = next + kChunkHeaderSize;
            if (next + 2 * kChunkHeaderSize >= end)
                break;
        }
    }
    if (!checkOnly)
        Replay_LinkRecords(lists);
    return true;
}

// 0x8252A690. Inflates the chunk through the compression arena's allocator and parses what comes out; a size that
// doesn't match the chunk's header fails.
bool Replay_LoadChunk(FixedPool* pool, ReplayRecordList** lists, const uint8_t* chunk, uint32_t size,
                            float* timeBase, int32_t typeLimit, bool checkOnly)
{
    uint32_t header[2] = {};
    std::memcpy(header, chunk, sizeof(header));
    const uint32_t packed = header[0];
    if (packed > size - kChunkHeaderSize)
        return false;
    const uint32_t unpacked = header[1];
    g_zlibFree = CompressionArena_Free;
    g_zlibAlloc = CompressionArena_Alloc;
    auto* const data = static_cast<uint8_t*>(Mem_Alloc(unpacked));
    ZStream stream = {};
    stream.nextIn = chunk + kChunkHeaderSize;
    stream.availIn = packed;
    stream.nextOut = data;
    stream.availOut = unpacked;
    stream.opaque = nullptr;
    stream.zalloc = Zlib_ZAlloc;
    stream.zfree = Zlib_ZFree;
    inflateInit2_(&stream);
    inflate(&stream);
    inflateReset(&stream);
    if (stream.totalOut != unpacked)
    {
        Mem_Free(data);
        return false;
    }
    const bool parsed = Replay_ParseRecords(pool, lists, data, unpacked, timeBase, typeLimit, checkOnly);
    Mem_Free(data);
    return parsed;
}

const uint32_t kReplayParsedRecordSizes[kReplayRecordTypes] = { // 0x82D8C530
    1,    32, 288, 28,  68, 8,   12,  12,  12,  12,  12, 16,  16,  8,   8,   8,   8,   8,   20,  48,  36,
    452,  4,  460, 452, 72, 12,  8,   12,  8,   16,  36, 36,  24,  12,  16,  28,  8,   64,  16,  32,  48,
    20,   8,  72,  20,  16, 284, 304, 12,  4,   8,   12, 1,   1,   1,   1,   4,   904, 924, 924, 8,   304,
    28,   28, 12,  4,   4,  12,  40,  8,   12,  16,  20, 12,  128, 4,   4,   4,   20,  112, 80,  8,   88,
    1072, 24, 16,  12,  8,  940, 12,  984, 12,  68,  12, 12,  912, 12,  16,  16,  16,  20,  176, 12,  12,
    96,   8,  1,   1,   1,  40,  8,   976, 64,  12,  12, 12,  12,  12,  12,  4,   1,
};
uint32_t g_mostReplayBlocks = 0; // 0x82E19EC4
uint32_t g_replayBlockCount = 0;        // 0x82E19EC8

namespace
{
constexpr uint32_t kRecordHeaderSize = 8; // {type, time}
constexpr int32_t kKeyType = 1;
constexpr int32_t kQuadType = 25;
constexpr int32_t kBlockSpawnType = 30;
constexpr int32_t kBlockSplitType = 32;
constexpr int32_t kBlockDestroyType = 33;
constexpr int32_t kModelValueType = 34;
constexpr int32_t kIdType = 51;
constexpr int32_t kBackgroundType = 59;
constexpr int32_t kBackgroundCopyType = 60;
constexpr int32_t kFlagType = 65;
constexpr int32_t kBoneBlendType = 74;
constexpr int32_t kModelSaveType = 86;
constexpr uint32_t kBackgroundSize = 0x39C;

// The types that go in the second list.
bool InSecondList(int32_t type)
{
    return type == 75 || type == 47 || type == 38 || type == 76 || type == 77 || type == 78 || type == 110;
}

// The types whose time the time base doesn't touch.
bool KeepsTime(int32_t type)
{
    return type == 76 || type == 77 || type == 78 || type == 110;
}

template <typename T>
void StoreAt(void* data, size_t offset, T value)
{
    std::memcpy(static_cast<uint8_t*>(data) + offset, &value, sizeof(T));
}

// A record from the pool with cleared data from the list's buffer, pushed onto the list. The port's data holds
// 64-bit pointers, so it gets twice the Xbox's size.
ReplayRecord* AddRecord(FixedPool* pool, ReplayRecordList* list, int32_t type, float time, uint32_t size)
{
    auto* const record = static_cast<ReplayRecord*>(FixedPool_Alloc(pool));
    *record = ReplayRecord{type, time, nullptr, size};
    record->payload = ChunkedArena_Alloc(&list->payloadArena, static_cast<int32_t>(size * 2), true, 16);
    std::memset(record->payload, 0, size * 2);
    *static_cast<ReplayRecord**>(Array_Push(&list->records)) = record;
    return record;
}

// Type 1's 20 bytes in the file.
struct KeyPayload
{
    float position[3];
    uint32_t rotation;
    uint32_t id;
};

// Type 25's 128 bytes in the file.
struct QuadPayload
{
    float corners[4][4];
    float newerEndDarkness;
    uint8_t unk44[4];
    float olderEndDarkness;
    uint8_t unk4C[4];
    uint32_t id; // 0x50
    uint8_t unk54[0x14];
    float stripStart; // 0x68
    uint8_t unk6C[8];
    float lifetime; // 0x74
    uint8_t unk78[8];
};
} // namespace

// 0x82518928. Each record is its {type, time} header then the type's file size of data. Types 30 and 33 count
// the blocks alive, and type 59 also adds a type 60 copy of its data to list 1.
bool Replay_ParseRecords(FixedPool* pool, ReplayRecordList** lists, const uint8_t* data, uint32_t size,
                            float* timeBase, int32_t typeLimit, bool checkOnly)
{
    uint32_t offset = kRecordHeaderSize;
    while (offset <= size)
    {
        struct
        {
            int32_t type;
            float time;
        } header;
        std::memcpy(&header, data + offset - kRecordHeaderSize, sizeof(header));
        const int32_t type = header.type;
        if (type <= 0 || type >= typeLimit)
            return false;
        if (type == kBlockSpawnType)
            ++g_replayBlockCount;
        else if (type == kBlockDestroyType)
            --g_replayBlockCount;
        if (g_mostReplayBlocks <= g_replayBlockCount)
            g_mostReplayBlocks = g_replayBlockCount;
        if (timeBase && !KeepsTime(type))
        {
            if (*timeBase < 0.0f)
                *timeBase = header.time;
            else
                header.time -= *timeBase;
        }
        const uint8_t* const payload = data + offset;
        const uint32_t next = offset + kReplayRecordDataSizes[type];
        if (next > size)
            return false;
        offset = next + kRecordHeaderSize;
        if (checkOnly)
            continue;

        ReplayRecordList* const list = lists[InSecondList(type) ? 1 : 0];
        ReplayRecord* const record = AddRecord(pool, list, type, header.time, kReplayParsedRecordSizes[type]);
        void* const recordData = record->payload;
        if (type == kKeyType)
        {
            KeyPayload key;
            std::memcpy(&key, payload, sizeof(key));
            auto* const out = static_cast<KeyRecord*>(recordData);
            out->position[0] = key.position[0];
            out->position[1] = key.position[1];
            out->position[2] = key.position[2];
            out->rotation = key.rotation;
            out->id = key.id;
            out->order = Array_Count(list->records);
            out->next = nullptr;
            out->previous = nullptr;
            continue;
        }
        if (type == kQuadType)
        {
            QuadPayload quad;
            std::memcpy(&quad, payload, sizeof(quad));
            auto* const out = static_cast<QuadRecord*>(recordData);
            for (int i = 0; i < 4; ++i)
            {
                out->corners[i][0] = quad.corners[i][0];
                out->corners[i][1] = quad.corners[i][1];
                out->corners[i][2] = quad.corners[i][2];
            }
            out->endDarkness[0] = quad.newerEndDarkness;
            out->endDarkness[1] = quad.olderEndDarkness;
            out->stripStart = quad.stripStart;
            out->id = quad.id;
            out->lifetime = quad.lifetime;
            out->wasAdded = 0;
            continue;
        }

        std::memcpy(recordData, payload, kReplayRecordDataSizes[type]);
        switch (type)
        {
        case kBlockSplitType: // its other block, none yet, and the two words after
            StoreAt<int32_t>(recordData, 0x10, -1);
            StoreAt<uint32_t>(recordData, 0x14, 0);
            StoreAt<uint32_t>(recordData, 0x18, 0);
            break;
        case kModelValueType:
            StoreAt<uint8_t>(recordData, 0x08, 0);
            break;
        case kIdType:
            // The Xbox nulls the previous record pointer at 0x04; the port's is already clear.
            break;
        case kFlagType: // the flagged byte, at 0x08 on the Xbox; the port's 8-byte link before it moves it to 0x10
            StoreAt<uint8_t>(recordData, 0x10, 1);
            break;
        case kBoneBlendType:
            StoreAt<float>(recordData, 0x08, -1.0f);
            break;
        case kModelSaveType:
            StoreAt<uint8_t>(recordData, 0x0C, 0);
            break;
        case kBackgroundType:
        {
            ReplayRecord* const copy =
                AddRecord(pool, lists[1], kBackgroundCopyType, record->time, kReplayParsedRecordSizes[kBackgroundType]);
            copy->payloadSize = kBackgroundSize;
            std::memcpy(copy->payload, recordData, kBackgroundSize);
            break;
        }
        default:
            break;
        }
    }
    return true;
}

namespace
{
// A link the Xbox keeps in a 4-byte slot of a record's data, and where the port's 8-byte one sits, as the record
// types' structs lay them out.
struct LinkSlot
{
    int32_t type;
    uint32_t xbox;
    uint32_t port;
};

constexpr LinkSlot kLinkSlots[] = {
    {1, 0x18, 0x18},   {1, 0x1C, 0x20},   {2, 0x11C, 0x120}, {3, 0x18, 0x18},   {4, 0x40, 0x40},   {18, 0x10, 0x10},
    {19, 0x20, 0x20},  {20, 0x20, 0x20},  {26, 0x08, 0x08},  {28, 0x08, 0x08},  {30, 0x08, 0x08},  {30, 0x0C, 0x10},
    {31, 0x18, 0x18},  {31, 0x1C, 0x20},  {31, 0x20, 0x28},  {32, 0x08, 0x08},  {32, 0x1C, 0x20},  {32, 0x20, 0x28},
    {33, 0x04, 0x08},  {33, 0x08, 0x10},  {33, 0x0C, 0x18},  {33, 0x10, 0x20},  {33, 0x14, 0x28},  {35, 0x0C, 0x10},
    {36, 0x18, 0x18},  {43, 0x04, 0x08},  {45, 0x0C, 0x10},  {45, 0x10, 0x18},  {46, 0x08, 0x08},  {46, 0x0C, 0x10},
    {49, 0x08, 0x08},  {51, 0x04, 0x08},  {52, 0x08, 0x08},  {63, 0x18, 0x18},  {64, 0x18, 0x18},  {65, 0x04, 0x08},
    {72, 0x0C, 0x10},  {73, 0x10, 0x10},  {82, 0x04, 0x08},  {85, 0x10, 0x10},  {85, 0x14, 0x18},  {87, 0x08, 0x08},
    {88, 0x04, 0x08},  {90, 0x08, 0x08},  {94, 0x04, 0x08},  {94, 0x08, 0x10},  {95, 0x08, 0x08},  {97, 0x04, 0x08},
    {97, 0x08, 0x10},  {98, 0x08, 0x08},  {98, 0x0C, 0x10},  {99, 0x08, 0x08},  {100, 0x08, 0x08}, {100, 0x0C, 0x10},
    {101, 0x0C, 0x10}, {103, 0x04, 0x08}, {103, 0x08, 0x10}, {104, 0x04, 0x08}, {104, 0x08, 0x10}, {106, 0x04, 0x08},
    {111, 0x04, 0x08}, {114, 0x08, 0x08}, {115, 0x08, 0x08}, {116, 0x08, 0x08}, {117, 0x08, 0x08}, {118, 0x08, 0x08},
    {119, 0x08, 0x08},
};

// The record's link for the Xbox slot, or null when its type has none there.
const ReplayRecord** Link(const ReplayRecord* record, uint32_t xbox)
{
    for (const LinkSlot& slot : kLinkSlots)
    {
        if (slot.type == record->type && slot.xbox == xbox)
            return reinterpret_cast<const ReplayRecord**>(static_cast<uint8_t*>(record->payload) + slot.port);
    }
    return nullptr;
}

// The Xbox slot of the link to the next record with the same key, 0 for the types without one.
uint32_t NextSlot(int32_t type)
{
    switch (type)
    {
    case 1:
    case 31:
        return 0x18;
    case 32:
        return 0x1C;
    case 33:
    case 45:
        return 0x10;
    case 30:
    case 94:
    case 97:
        return 0x08;
    case 46:
    case 98:
    case 100:
        return 0x0C;
    case 85:
        return 0x14;
    case 103:
    case 104:
        return 0x04;
    default:
        return 0;
    }
}

// Per record type, each key's latest record so far, by its index in list 0.
using RecordMaps = std::array<std::unordered_map<uint32_t, int32_t>, kReplayRecordTypes>;

ReplayRecord* RecordAt(const ReplayRecordList* list, int32_t index)
{
    if (index < 0 || static_cast<uint32_t>(index) >= Array_Count(list->records))
        return nullptr;
    return *static_cast<ReplayRecord**>(Array_At(list->records, static_cast<uint32_t>(index)));
}

uint32_t Word(const ReplayRecord* record, uint32_t offset)
{
    uint32_t value;
    std::memcpy(&value, static_cast<const uint8_t*>(record->payload) + offset, sizeof(value));
    return value;
}

// 0x82522B38. Points the slot at the latest record of the types with the key, leaving it alone when there's none.
void ReplayRecordList_FindLatest(const ReplayRecordList* list, const RecordMaps& maps, uint32_t key,
                            const ReplayRecord** slot, std::initializer_list<int32_t> types)
{
    const ReplayRecord* latest = nullptr;
    int32_t latestIndex = -1;
    for (const int32_t type : types)
    {
        const auto found = maps[type].find(key);
        if (found == maps[type].end() || found->second <= latestIndex)
            continue;
        latestIndex = found->second;
        latest = RecordAt(list, latestIndex);
    }
    if (latest)
        *slot = latest;
}

// 0x825228C8. The latest record of each type with the key takes the record as its next, unless it has one.
void ReplayRecordList_LinkNext(const ReplayRecordList* list, const RecordMaps& maps, uint32_t key,
                            const ReplayRecord* record, std::initializer_list<int32_t> types)
{
    for (const int32_t type : types)
    {
        const auto found = maps[type].find(key);
        if (found == maps[type].end())
            continue;
        const ReplayRecord* const earlier = RecordAt(list, found->second);
        const uint32_t next = NextSlot(earlier->type);
        if (const ReplayRecord** const slot = next ? Link(earlier, next) : nullptr; slot && !*slot)
            *slot = record;
    }
}
} // namespace

// 0x82518DA0. Each record of list 0 gets the latest earlier records of its kinds with its key, and those that chain
// forward take it as their next. The maps are std::unordered_map, whose destructor stands in for 0x825195E0.
void Replay_LinkRecords(ReplayRecordList** lists)
{
    const ReplayRecordList* const list = lists[0];
    RecordMaps maps;
    for (int32_t index = 0;; ++index)
    {
        ReplayRecord* const record = RecordAt(list, index);
        if (!record)
            break;
        const auto word = [record](uint32_t offset) { return Word(record, offset); };
        const auto find = [&](uint32_t xbox, uint32_t key, std::initializer_list<int32_t> types) {
            ReplayRecordList_FindLatest(list, maps, key, Link(record, xbox), types);
        };
        const auto link = [&](uint32_t key, std::initializer_list<int32_t> types) {
            ReplayRecordList_LinkNext(list, maps, key, record, types);
        };
        const int32_t type = record->type;
        uint32_t key = 0;
        switch (type)
        {
        case 1:
            key = word(0x10);
            find(0x1C, key, {1});
            link(key, {1});
            break;
        case 2:
        case 3:
        case 63:
        case 72:
            key = word(type == 72 ? 0x04 : 0x00);
            find(type == 2 ? 0x11C : type == 72 ? 0x0C : 0x18, key, {2, 3, 72, 63});
            break;
        case 4:
            key = word(0x00) * 4 + word(0x04);
            find(0x40, key, {4});
            break;
        case 18:
            key = word(0x0C);
            find(0x10, key, {18});
            break;
        case 19:
            key = word(0x10);
            find(0x20, key, {19});
            break;
        case 20:
            key = word(0x00);
            find(0x20, key, {20});
            break;
        case 26:
        case 28:
        case 49:
        case 90:
        case 99:
        case 114:
        case 115:
        case 116:
        case 117:
        case 118:
        case 119:
            key = word(0x00);
            find(0x08, key, {type});
            break;
        case 30:
            key = word(0x00);
            find(0x0C, key, {33, 32, 31, 30});
            link(key, {33, 32, 31, 30});
            break;
        case 31:
            key = word(0x04);
            find(0x1C, key, {33, 32, 31, 30});
            find(0x20, key, {30});
            link(key, {33, 32, 31, 30});
            break;
        case 32:
            key = word(0x04);
            find(0x20, key, {33, 32, 31, 30});
            find(0x08, key, {31});
            link(key, {33, 32, 31, 30});
            break;
        case 33:
            key = word(0x00);
            find(0x14, key, {33, 32, 31, 30});
            find(0x08, key, {64, 73});
            find(0x0C, key, {28});
            find(0x04, key, {30});
            link(key, {33, 32, 31, 30});
            break;
        case 35:
        case 36:
            key = word(0x00);
            find(type == 35 ? 0x0C : 0x18, key, {35, 36});
            break;
        case 39:
            key = word(0x08);
            break;
        case 40:
            key = word(0x14);
            break;
        case 41:
            key = word(0x20);
            break;
        case 42:
        case 62:
        case 81:
        case 83:
        case 105:
            key = word(0x00);
            break;
        case 43:
            key = word(0x00);
            find(0x04, key, {39, 40, 41, 42});
            break;
        case 45:
            key = word(0x00) * 6 + word(0x04);
            find(0x0C, key, {45});
            link(key, {45});
            break;
        case 46:
        case 98:
        case 100:
            key = word(0x00);
            find(0x08, key, {type});
            link(key, {type});
            break;
        case 51:
        case 111:
            find(0x04, 0, {type});
            break;
        case 52:
        case 95:
            find(0x08, 0, {type});
            break;
        case 64:
        case 73:
            key = word(type == 64 ? 0x00 : 0x04);
            find(type == 64 ? 0x18 : 0x10, key, {64, 73});
            break;
        case 65: // the effect's spawn, a type 62 record
            key = word(0x00);
            find(0x04, key, {62});
            break;
        case 82: // the effect's type 81 record
            key = word(0x00);
            find(0x04, key, {81});
            break;
        case 85:
            key = word(0x00);
            find(0x10, key, {85});
            link(key, {85});
            break;
        case 87:
        case 88:
            key = word(0x00);
            find(type == 87 ? 0x08 : 0x04, key, {87, 88});
            break;
        case 94:
        case 97:
            find(0x04, 0, {type});
            link(0, {type});
            break;
        case 101:
            key = word(0x00);
            find(0x0C, key, {101});
            break;
        case 103:
        case 104:
            find(0x08, 0, {103, 104});
            link(0, {103, 104});
            break;
        case 106: // the object's type 105 record
            key = word(0x00);
            find(0x04, key, {105});
            break;
        default:
            continue;
        }
        if (static_cast<int32_t>(key) < 0)
            continue;
        maps[type][key] = index;
    }
}
