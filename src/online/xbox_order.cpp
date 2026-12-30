#include "online/xbox_order.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <utility>

#include "core/zlib.h"
#include "game/replay_recorder.h"
#include "game/vehicle_spawn.h"

namespace online
{
namespace
{
constexpr uint32_t kClipMagic = 0xBEEF;
constexpr size_t kClipHeaderSize = 12;

constexpr float kVersion = 39.0f;
constexpr float kOldVersion = 32.0f;
constexpr int32_t kTypeEnd = 121; // the types a replay may hold are below it
constexpr int32_t kOldTypeEnd = 109;
constexpr size_t kOldHeaderSize = offsetof(ReplaySaveHeader, needsDlc);

constexpr size_t kChunkHeaderSize = 8;  // {packed size, size}
constexpr size_t kRecordHeaderSize = 8; // {type, time}
// The game's recorder makes chunks of 256 KB and stops at 6 MB packed.
constexpr size_t kMaxChunk = 0x100000;
constexpr size_t kMaxUnpacked = 0x8000000;

// A run of a struct that isn't 32-bit words: numbers of another width, or bytes and 8-bit text with a width of 1.
struct Part
{
    uint16_t at;
    uint16_t size;
    uint8_t width;
};

constexpr Part kReplayHeader[] = {
    {offsetof(ReplaySaveHeader, hasReplayData), 4, 1},
    {offsetof(ReplaySaveHeader, isGameReplay), 4, 1},
    {offsetof(ReplaySaveHeader, isOnline), 8, 1},
    {offsetof(ReplaySaveHeader, ownerXuid), 8, 8},
    {offsetof(ReplaySaveHeader, title), sizeof(ReplaySaveHeader::title), 2},
    {offsetof(ReplaySaveHeader, signature), sizeof(ReplaySaveHeader::signature), 1},
};

constexpr Part kBlueprint[] = {
    {0x00, 2, 2},    // blockCount
    {0x02, 2, 1},    // isConnected, flags
    {0x20, 0x40, 1}, // name, a text's key
    {0x78, 4, 1},    // nameIsText
};
constexpr Part kNamedBlueprint[] = {
    {0x00, 2, 2},
    {0x02, 2, 1},
    {0x20, 0x40, 2}, // name, in UTF-16
    {0x78, 4, 1},
};
constexpr Part kBlueprintBlock[] = {{0x00, 8, 1}};

// AvatarParams, which types 21, 23, 24, 58 to 60, 89 and 91 have after the object's id. All but the first three have
// a second one at kSecondParams, with what the object's class adds.
constexpr Part kAvatarParams[] = {
    {0x00, 2, 2},     // size
    {0x02, 0x82, 1},  // tagName, definitionName
    {0xE0, 2, 2},     // attachedFxBone
    {0xE2, 2, 1},
    {0xE4, 4, 2},     // elementId, linkedElementId
    {0xEC, 4, 1},     // skipsScriptHandle
    {0x120, 0x40, 1}, // collisionSoundName
    {0x170, 0x40, 1}, // collisionEffectName
};
constexpr size_t kAvatarParamsSize = 0x1C0;
constexpr size_t kSecondParams = 4 + kAvatarParamsSize;
// Type 91's second one is an actor's up to half its indicatorName; these follow the avatar's.
constexpr Part kActorParams[] = {
    {0x20, 4, 2},    // droneIdleKind, actorFlags
    {0x24, 8, 1},    // modelValues
    {0x34, 0x20, 1}, // indicatorName
};

// The other types' data, by type.
constexpr Part kBoneAdded[] = {{0x18, 0x104, 1}};         // 2: isAvatar, name
constexpr Part kFlags[] = {{0x04, 4, 1}};                 // 34, 52, 86, 114, 116 to 119: after the object's id
constexpr Part kSliderName[] = {{0x04, 0x40, 1}};         // 44
constexpr Part kWater[] = {{0x34, 4, 1}, {0x3C, 4, 1}, {0x70, 4, 1}, {0x9C, 4, 1}, {0xA0, 4, 1}}; // 47, 48: colours
constexpr Part kEffectSpawn[] = {{0xE0, 4, 1}, {0x11C, 4, 1}}; // 62: placementFlags, ofType
constexpr Part kBoneScale[] = {{0x0C, 4, 1}};             // 73
constexpr Part kDecal[] = {{0x64, 0x0C, 1}};              // 80: growsWithAge
constexpr Part kFx[] = {{0x08, 5, 1}, {0x4D, 3, 1}};      // 81, 83: five counts, then 16 unaligned words
constexpr Part kResult[] = {{0x00, 4, 1}, {0x10, 4, 1}};  // 102: each of its results
constexpr Part kScoreFlags[] = {{0x00, 4, 1}};            // 96, 112
constexpr Part kOldScoreRow[] = {{0x04, 4, 1}, {0x10, 0x20, 2}};            // 96: shown, name
constexpr Part kScoreRow[] = {{0x04, 4, 1}, {0x10, 0x20, 2}, {0x30, 8, 8}}; // 112: likewise, then the XUID
constexpr Part kScoreSide[] = {{0x04, 0x100, 2}};         // 96, 112: name

constexpr size_t kFxCounts = 0x08;
constexpr uint32_t kFxWords = 16;
constexpr size_t kAnimEvents = 0x34;               // type 4's pointer
constexpr size_t kEffectPointers[] = {0xE4, 0xFC}; // type 62's

void TurnNumbers(uint8_t* data, size_t size, size_t width)
{
    if (width == 1)
        return;
    for (; size >= width; data += width, size -= width)
        std::reverse(data, data + width);
}

// Turns the parts, and everything outside them as 32-bit words.
void TurnFields(std::span<uint8_t> data, std::span<const Part> parts)
{
    size_t at = 0;
    for (const Part& part : parts)
    {
        TurnNumbers(data.data() + at, part.at - at, 4);
        TurnNumbers(data.data() + part.at, part.size, part.width);
        at = size_t{part.at} + part.size;
    }
    TurnNumbers(data.data() + at, data.size() - at, 4);
}

// A word that hasn't been turned yet.
uint32_t ReadWord(const uint8_t* data, Order order)
{
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i)
        value |= uint32_t{data[i]} << (order == Order::FromXbox ? 24 - 8 * i : 8 * i);
    return value;
}

// A word of the order everything is turned to.
void WriteWord(uint8_t* data, uint32_t value, Order order)
{
    for (int i = 0; i < 4; ++i)
        data[i] = static_cast<uint8_t>(value >> (order == Order::ToXbox ? 24 - 8 * i : 8 * i));
}

// Types 96 and 112: the flags and the shown row, eight rows and two sides.
void TurnScores(std::span<uint8_t> data, size_t rowSize, std::span<const Part> row)
{
    constexpr size_t kRowsAt = 8;
    constexpr size_t kRows = 8;
    constexpr size_t kSideSize = 0x104;
    TurnFields(data.first(kRowsAt), kScoreFlags);
    for (size_t i = 0; i < kRows; ++i)
        TurnFields(data.subspan(kRowsAt + i * rowSize, rowSize), row);
    for (size_t at = kRowsAt + kRows * rowSize; at < data.size(); at += kSideSize)
        TurnFields(data.subspan(at, kSideSize), kScoreSide);
}

// Type 102: eight results, then four words.
void TurnResults(std::span<uint8_t> data)
{
    constexpr size_t kResults = 8;
    constexpr size_t kResultSize = 20;
    for (size_t i = 0; i < kResults; ++i)
        TurnFields(data.subspan(i * kResultSize, kResultSize), kResult);
    TurnFields(data.subspan(kResults * kResultSize), {});
}

// Whether the values an effect's five counts ask for are in the record; the game reads on past its end.
bool FxFits(std::span<const uint8_t> data)
{
    const uint8_t* const counts = data.data() + kFxCounts; // of objects, vectors, assets, floats and words
    return counts[0] + counts[1] * 4u + counts[2] + counts[3] + counts[4] <= kFxWords;
}

// A record's data, of its type's size. The pointers the Xbox leaves in two types are cleared, as the port records them.
bool TurnRecord(int32_t type, std::span<uint8_t> data, Order order)
{
    switch (type)
    {
    case 2:
        TurnFields(data, kBoneAdded);
        break;
    case 4:
        TurnFields(data, {});
        if (order == Order::FromXbox)
            std::fill_n(data.begin() + kAnimEvents, 4, uint8_t{0});
        break;
    case 21:
    case 23:
    case 24:
        TurnFields(data.first(4), {});
        TurnFields(data.subspan(4), kAvatarParams);
        break;
    case 58:
    case 59:
    case 60:
    case 89:
    case 91:
        TurnFields(data.first(4), {});
        TurnFields(data.subspan(4, kAvatarParamsSize), kAvatarParams);
        TurnFields(data.subspan(kSecondParams, kAvatarParamsSize), kAvatarParams);
        if (type == 91)
            TurnFields(data.subspan(kSecondParams + kAvatarParamsSize), kActorParams);
        else
            TurnFields(data.subspan(kSecondParams + kAvatarParamsSize), {});
        break;
    case 34:
    case 52:
    case 86:
    case 114:
    case 116:
    case 117:
    case 118:
    case 119:
        TurnFields(data, kFlags);
        break;
    case 44:
        TurnFields(data, kSliderName);
        break;
    case 47:
    case 48:
        TurnFields(data, kWater);
        break;
    case 62:
        TurnFields(data, kEffectSpawn);
        if (order == Order::FromXbox)
        {
            for (const size_t at : kEffectPointers)
                std::fill_n(data.begin() + static_cast<ptrdiff_t>(at), 4, uint8_t{0});
        }
        break;
    case 73:
        TurnFields(data, kBoneScale);
        break;
    case 80:
        TurnFields(data, kDecal);
        break;
    case 81:
    case 83:
        if (!FxFits(data))
            return false;
        TurnFields(data, kFx);
        break;
    case 96:
        TurnScores(data, 0x30, kOldScoreRow);
        break;
    case 102:
        TurnResults(data);
        break;
    case 112:
        TurnScores(data, 0x38, kScoreRow);
        break;
    default: // words, or a single byte
        TurnFields(data, {});
        break;
    }
    return true;
}

// A chunk's records. Fewer bytes at the end than a record's header are left alone, as the game passes over them.
bool TurnRecords(std::span<uint8_t> data, int32_t typeEnd, Order order)
{
    while (data.size() >= kRecordHeaderSize)
    {
        const auto type = static_cast<int32_t>(ReadWord(data.data(), order));
        if (type <= 0 || type >= typeEnd)
            return false;
        const size_t size = kReplayRecordDataSizes[type];
        if (size > data.size() - kRecordHeaderSize)
            return false;
        TurnFields(data.first(kRecordHeaderSize), {});
        if (!TurnRecord(type, data.subspan(kRecordHeaderSize, size), order))
            return false;
        data = data.subspan(kRecordHeaderSize + size);
    }
    return true;
}

// Fills out, whose size must be what comes out. The port's zlib allocates nothing through the stream.
bool Inflate(std::span<const uint8_t> packed, std::vector<uint8_t>* out)
{
    constexpr int32_t kStreamEnd = 1;
    ZStream stream = {};
    stream.nextIn = packed.data();
    stream.availIn = static_cast<uint32_t>(packed.size());
    stream.nextOut = out->data();
    stream.availOut = static_cast<uint32_t>(out->size());
    if (inflateInit2_(&stream) != 0)
        return false;
    const int32_t result = inflate(&stream);
    inflateReset(&stream);
    return result == kStreamEnd && stream.totalOut == out->size();
}

// Adds a chunk with the data packed.
bool AddChunk(std::span<const uint8_t> data, Order order, std::vector<uint8_t>* out)
{
    constexpr int32_t kStreamEnd = 1;
    const size_t at = out->size();
    const size_t room = data.size() + data.size() / 1024 + 64; // more than zlib's stored blocks need
    out->resize(at + kChunkHeaderSize + room);
    ZStream stream = {};
    stream.nextIn = data.data();
    stream.availIn = static_cast<uint32_t>(data.size());
    stream.nextOut = out->data() + at + kChunkHeaderSize;
    stream.availOut = static_cast<uint32_t>(room);
    if (Zlib_DeflateInit2(&stream) != 0)
        return false;
    const int32_t result = Zlib_Deflate(&stream);
    Zlib_DeflateEnd(&stream);
    if (result != kStreamEnd)
        return false;
    WriteWord(out->data() + at, stream.totalOut, order);
    WriteWord(out->data() + at + 4, static_cast<uint32_t>(data.size()), order);
    out->resize(at + kChunkHeaderSize + stream.totalOut);
    return true;
}
} // namespace

bool TurnBlueprint(std::vector<uint8_t>& data, Order order)
{
    constexpr size_t kBlocksAt = offsetof(VehicleBlueprint, blocks);
    constexpr size_t kBlockSize = sizeof(VehicleBlueprintBlock);
    if (data.size() < kBlocksAt)
        return false;
    const size_t blocks = order == Order::FromXbox ? data[0] << 8 | data[1] : data[1] << 8 | data[0];
    if (blocks > (data.size() - kBlocksAt) / kBlockSize)
        return false;
    const std::span<uint8_t> all(data);
    if (data[offsetof(VehicleBlueprint, nameIsText)])
        TurnFields(all.first(kBlocksAt), kNamedBlueprint);
    else
        TurnFields(all.first(kBlocksAt), kBlueprint);
    for (size_t i = 0; i < blocks; ++i)
        TurnFields(all.subspan(kBlocksAt + i * kBlockSize, kBlockSize), kBlueprintBlock);
    return true;
}

bool TurnReplay(std::span<const uint8_t> replay, Order order, std::vector<uint8_t>* out)
{
    if (replay.size() < kOldHeaderSize)
        return false;
    const auto version = std::bit_cast<float>(ReadWord(replay.data() + offsetof(ReplaySaveHeader, version), order));
    if (version != kVersion && version != kOldVersion)
        return false;
    const size_t headerSize = version == kVersion ? sizeof(ReplaySaveHeader) : kOldHeaderSize;
    const int32_t typeEnd = version == kVersion ? kTypeEnd : kOldTypeEnd;
    if (replay.size() < headerSize)
        return false;

    std::vector<uint8_t> turned(replay.begin(), replay.begin() + static_cast<ptrdiff_t>(headerSize));
    TurnFields(turned, kReplayHeader);
    replay = replay.subspan(headerSize);
    size_t unpacked = 0;
    std::vector<uint8_t> records;
    while (replay.size() > kChunkHeaderSize) // as the game does, which leaves a chunk with nothing in it
    {
        const size_t packedSize = ReadWord(replay.data(), order);
        const size_t size = ReadWord(replay.data() + 4, order);
        replay = replay.subspan(kChunkHeaderSize);
        unpacked += size;
        if (packedSize > replay.size() || size > kMaxChunk || unpacked > kMaxUnpacked)
            return false;
        records.assign(size, 0);
        if (!Inflate(replay.first(packedSize), &records) || !TurnRecords(records, typeEnd, order) ||
            !AddChunk(records, order, &turned))
            return false;
        replay = replay.subspan(packedSize);
    }
    *out = std::move(turned);
    return true;
}

bool TurnClip(std::span<const uint8_t> clip, Order order, std::vector<uint8_t>* out)
{
    if (clip.size() < kClipHeaderSize || ReadWord(clip.data(), order) != kClipMagic)
        return false;
    const size_t blueprintSize = ReadWord(clip.data() + 4, order);
    const size_t replaySize = ReadWord(clip.data() + 8, order);
    clip = clip.subspan(kClipHeaderSize);
    if (blueprintSize > clip.size() || replaySize > clip.size() - blueprintSize)
        return false;

    std::vector<uint8_t> blueprint(clip.begin(), clip.begin() + static_cast<ptrdiff_t>(blueprintSize));
    if (blueprintSize && !TurnBlueprint(blueprint, order))
        return false;
    std::vector<uint8_t> replay;
    if (!TurnReplay(clip.subspan(blueprintSize, replaySize), order, &replay))
        return false;

    std::vector<uint8_t> turned(kClipHeaderSize);
    WriteWord(turned.data(), kClipMagic, order);
    WriteWord(turned.data() + 4, static_cast<uint32_t>(blueprint.size()), order);
    WriteWord(turned.data() + 8, static_cast<uint32_t>(replay.size()), order);
    turned.insert(turned.end(), blueprint.begin(), blueprint.end());
    turned.insert(turned.end(), replay.begin(), replay.end());
    *out = std::move(turned);
    return true;
}
} // namespace online
