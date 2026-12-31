#include "core/caff.h"

#include <algorithm>
#include <cstring>

#include "core/string_util.h"

CaffSectionType g_caffSectionTypes[kCaffSectionTypeCount];
CaffSectionType g_caffDataSectionType;
uint8_t g_caffSectionTypeCount;
CaffHost g_caffHost;
int32_t g_caffLoadsInFlight; // 0x82DA8BE0

namespace
{
constexpr const char kCaffMagic[] = "CAFF";
constexpr const char kCaffDeltaMagic[] = "CAFD";
constexpr const char kCaffDeltaVersion[] = "26.10.06.0037";
constexpr uint32_t kDeltaVersionLength = 16;
constexpr uint32_t kDeltaPadding = 64; // room past a compressed info for the host's expand to work in place
constexpr uint32_t kHeaderRecord = 0;
constexpr uint32_t kFirstSectionRecord = 3;
constexpr const char kCaffVersion[] = "07.08.06.0036";
constexpr uint32_t kCaffVersionLength = 13;
constexpr uint32_t kStreamPadding = 68; // extra bytes allocated past each stream and unstreamed section

uint32_t AlignUp(uint32_t value, uint32_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

uint32_t LoadU32(const void* address)
{
    uint32_t value;
    std::memcpy(&value, address, sizeof(value));
    return value;
}

void StoreU32(void* address, uint32_t value)
{
    std::memcpy(address, &value, sizeof(value));
}

// The section a record or symbol names, 1-based as the format stores it.
CaffSection& SectionAt(const Caff* caff, uint32_t index)
{
    return caff->sections[index - 1];
}

const CaffSymbol& SymbolAt(const Caff* caff, uint32_t index)
{
    return caff->symbols[index - 1];
}

// Inlined into ParseInfo: swaps count 4-byte values in place.
void SwapArray(const void* values, uint32_t count)
{
    auto* bytes = static_cast<uint8_t*>(const_cast<void*>(values));
    for (uint32_t i = 0; i < count; ++i)
        Caff_Swap(bytes + i * 4, 4);
}

void SwapSwapRecords(CaffSwapRecord* records, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
    {
        CaffSwapRecord& record = records[i];
        Caff_Swap(&record.symbol, 4);
        Caff_Swap(&record.elementSize, 4);
        Caff_Swap(&record.count, 4);
        Caff_Swap(&record.stride, 4);
        Caff_Swap(&record.elementCount, 4);
    }
}

void SwapRelocRecords(CaffRelocRecord* records, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
    {
        CaffRelocRecord& record = records[i];
        Caff_Swap(&record.fromSymbol, 4);
        Caff_Swap(&record.toSymbol, 4);
        Caff_Swap(&record.count, 4);
    }
}

// What the open, the header read and Caff_EndFailedLoad pass the host: hostSource is never set, so the context.
uintptr_t HostSource(const Caff* caff)
{
    return caff->hostSource ? caff->hostSource : reinterpret_cast<uintptr_t>(caff->allocContext);
}

// What the stream and section steps pass the host.
uintptr_t AllocContext(const Caff* caff)
{
    return reinterpret_cast<uintptr_t>(caff->allocContext);
}

uint32_t DeltaOffset(const Caff* delta, uint32_t index)
{
    uint32_t offset = 0;
    if (delta)
        CaffDelta_GetBlockOffset(delta, index, &offset);
    return offset;
}

// Where a part smaller than its fileSize is read: near the end of its block, for the host's expand to work in place.
uint32_t TailAddress(uint32_t start, uint32_t fileSize, uint32_t size)
{
    return (start + fileSize - size + 67) & ~3u;
}

// The end of a part's data as it was read, where the next part's first bytes are.
uint32_t ReadEnd(uint32_t start, uint32_t fileSize, uint32_t size, uint32_t offset)
{
    const uint32_t end = start + fileSize;
    return size < fileSize ? ((end + offset - size + 67) & ~3u) - offset + size : end;
}

// As Caff_NeedsSwap: the Xbox swaps deltas that aren't big-endian, the port those that are.
bool DeltaNeedsSwap(const CaffDeltaHeader* header)
{
    return header->bigEndian == 1;
}

// Port only: a failure while the delta's info loads also frees the Caff it patches, which the Xbox leaks.
uint32_t FailDelta(Caff* delta)
{
    Caff* base = delta->deltaBase;
    delta->deltaBase = nullptr;
    base->deltaBase = nullptr;
    Caff_Free(base);
    return Caff_EndFailedLoad(delta, delta->callback);
}

// Reads one stream or section, in place when the host's readAndExpand does it.
uint32_t HostRead(const Caff* caff, bool inPlace, uint32_t offset, uint32_t size, uint32_t dest, uint32_t fileSize)
{
    if (inPlace)
        return g_caffHost.readAndExpand(AllocContext(caff), offset, size, Caff_Pointer(dest), fileSize);
    return g_caffHost.read(AllocContext(caff), offset, size, Caff_Pointer(dest));
}
} // namespace

// 0x82C4F670
void CaffStream_Init(CaffStream* stream, CaffCallback callback, void* allocContext)
{
    stream->callback = callback;
    stream->allocContext = allocContext;
    stream->error = 0;
    stream->status = kCaffStreamIdle;
    stream->stage = 0;
    stream->caff = nullptr;
    stream->received = 0;
    stream->section = nullptr;
    stream->stream = nullptr;
    stream->remaining = sizeof(CaffHeader);
}

// 0x82C4F668 (ReturnConst_40, the Xbox CaffStream's 40 bytes). Its only caller, BundleReader_Begin, sizes a
// CaffStream with it, so the port returns the native size.
uint32_t CaffStream_Size()
{
    return sizeof(CaffStream);
}

// 0x82C4F6A8
void CaffStream_GetCaff(const CaffStream* stream, Caff** caff)
{
    *caff = stream->caff;
}

// 0x82C4F6B8
uint32_t CaffStream_GetStatus(const CaffStream* stream)
{
    return stream->status;
}

// 0x82C4F6C0. Returns 0 once both streams have been read.
uint32_t CaffStream_NextStream(CaffStream* stream)
{
    if (stream->stream)
    {
        if (stream->remaining)
            return 1;
        ++stream->stream;
        if (stream->stream - stream->caff->header->streams >= kCaffStreamCount)
            return 0;
    }
    else
    {
        stream->stream = stream->caff->header->streams;
    }
    stream->received = 0;
    stream->remaining = stream->stream->fileSize;
    return 1;
}

// 0x82C4F730. Returns 0 once every section has been read.
uint32_t CaffStream_NextSection(CaffStream* stream)
{
    Caff* caff = stream->caff;
    if (stream->section)
    {
        if (stream->remaining)
            return 1;
        ++stream->section;
        if (stream->section - caff->sections >= caff->header->sectionCount)
            return 0;
    }
    else
    {
        stream->section = caff->sections;
    }
    stream->received = 0;
    stream->remaining = stream->section->fileSize;
    return 1;
}

// 0x82C4F7A0. Copies what it can of the current target: the header, a stream, then each section.
void CaffStream_CopyToTarget(CaffStream* stream, const uint8_t** data, uint32_t* size)
{
    uint8_t* target;
    if (!stream->stream)
        target = reinterpret_cast<uint8_t*>(stream->caff->header);
    else if (stream->section)
        target = Caff_Pointer(stream->section->dataPadding + stream->section->data);
    else
        target = Caff_Pointer(stream->stream->data);

    const uint32_t count = std::min(stream->remaining, *size);
    std::memcpy(target + stream->received, *data, count);
    stream->received += count;
    stream->remaining -= count;
    *data += count;
    *size -= count;
}

// 0x82C4F850. Runs the load as far as the data allows; returns kCaffStreamIdle when it wants more.
uint32_t CaffStream_Feed(CaffStream* stream, const void* data, uint32_t size)
{
    if (!size || stream->status != kCaffStreamIdle)
    {
        if (stream->status == kCaffStreamRunning)
        {
            stream->error = 3;
            stream->status = kCaffStreamFailed;
            return stream->status;
        }
        if (stream->status == kCaffStreamCancelled)
        {
            stream->error = 4;
            stream->callback(stream->caff, stream->allocContext, 1);
        }
        if (stream->status && stream->status != kCaffStreamDone)
            stream->status = kCaffStreamFailed;
        return stream->status;
    }

    const auto* cursor = static_cast<const uint8_t*>(data);
    uint32_t left = size;
    stream->status = kCaffStreamRunning;
    do
    {
        if (!left)
            stream->status = kCaffStreamIdle;

        bool failed = false;   // out of memory or a bad file
        bool outOfMemory = false;
        Caff* caff = stream->caff;
        switch (stream->stage)
        {
        case 0:
            if (Caff_CreateForStream("stream", stream->callback, stream->allocContext, &stream->caff, kCaffStreamed, 1))
                outOfMemory = true;
            else
                stream->stage = 1;
            break;
        case 1:
            CaffStream_CopyToTarget(stream, &cursor, &left);
            if (!stream->remaining)
            {
                caff->flags |= kCaffHeaderRead;
                stream->stage = 2;
                stream->status = kCaffStreamRunning;
            }
            break;
        case 2:
            if (Caff_CheckHeader(caff))
            {
                stream->error = 1;
                failed = true;
                break;
            }
            caff->flags |= kCaffHeaderChecked;
            if (Caff_AllocateStreams(caff))
                outOfMemory = true;
            else
                stream->stage = 3;
            break;
        case 3:
            if (CaffStream_NextStream(stream))
            {
                CaffStream_CopyToTarget(stream, &cursor, &left);
            }
            else
            {
                stream->status = kCaffStreamRunning;
                stream->stage = 4;
            }
            break;
        case 4:
            caff->flags |= kCaffOwnsStreams;
            Caff_ParseInfo(caff, true, false);
            stream->stage = 5;
            stream->status = kCaffStreamRunning;
            break;
        case 5:
            caff->flags |= kCaffOwnsStreams;
            if (Caff_AllocateSections(caff, true))
                outOfMemory = true;
            else
                stream->stage = 6;
            break;
        case 6:
            if (CaffStream_NextSection(stream))
            {
                CaffStream_CopyToTarget(stream, &cursor, &left);
            }
            else
            {
                stream->status = kCaffStreamRunning;
                stream->stage = 7;
            }
            break;
        case 7:
            Caff_ShrinkInfo(caff);
            Caff_ParseInfo(caff, true, true);
            Caff_ShrinkSections(caff);
            Caff_ApplyFixups(caff);
            Caff_FreeFixups(caff);
            caff->flags |= kCaffLoaded;
            Caff_CountSymbols(caff);
            stream->status = kCaffStreamDone;
            if (stream->callback)
                stream->callback(caff, stream->allocContext, 0);
            break;
        default:
            failed = true;
            break;
        }

        if (outOfMemory)
        {
            stream->error = 2;
            failed = true;
        }
        if (failed)
            stream->status = kCaffStreamFailed;
    } while (stream->status == kCaffStreamRunning);

    if (stream->status && stream->status != kCaffStreamDone)
        stream->status = kCaffStreamFailed;
    return stream->status;
}

// 0x82A027D8
void Caff_Swap(void* value, uint32_t size)
{
    if (size == 2 || size == 4 || size == 8)
    {
        auto* bytes = static_cast<uint8_t*>(value);
        std::reverse(bytes, bytes + size);
    }
}

// 0x82A03BD8. The ELF hash, over signed characters.
uint32_t Caff_Checksum(const void* data, uint32_t size)
{
    const auto* bytes = static_cast<const int8_t*>(data);
    uint32_t hash = 0;
    for (uint32_t i = 0; i < size; ++i)
    {
        hash = (hash << 4) + static_cast<uint32_t>(static_cast<int32_t>(bytes[i]));
        const uint32_t high = hash & 0xF0000000;
        if (high)
            hash ^= (high >> 24) | high;
    }
    return hash;
}

// 0x829FFB88. The Xbox swaps files without the big-endian flag; this little-endian port swaps those with it.
bool Caff_NeedsSwap(const Caff* caff)
{
    return (caff->header->flags & kCaffBigEndian) != 0;
}

// 0x82A00FC0
bool Caff_IsLoaded(const Caff* caff)
{
    return (caff->flags & kCaffLoaded) != 0;
}

// 0x829FF478. The Xbox clears the block even when the allocation failed; the port skips that.
void* Caff_AllocateZeroed(void* context, uint32_t size)
{
    void* block = g_caffDataSectionType.allocate(context, size, 4);
    if (block)
        std::memset(block, 0, size);
    return block;
}

// 0x829FF4F0. Reuses *out when it already has a delta base; returns 1 if allocation fails.
// The header is read to the alignment, so the block has room past headerStorage for that.
uint32_t Caff_CreateForStream(const char* name, CaffCallback callback, void* allocContext, Caff** out,
                              uint32_t flags, uint32_t alignment)
{
    if (*out && (*out)->deltaBase)
        return 0;

    const uint32_t headerSize = static_cast<uint32_t>(sizeof(CaffHeader));
    const uint32_t size = static_cast<uint32_t>(sizeof(Caff)) - headerSize + AlignUp(headerSize, alignment);
    auto* caff = static_cast<Caff*>(Caff_AllocateZeroed(allocContext, size));
    if (!caff)
        return 1;
    caff->alignment = alignment;
    caff->name = caff->nameBuffer;
    caff->readOffset = 0;
    caff->errors = 0;
    caff->header = reinterpret_cast<CaffHeader*>(caff->headerStorage);
    caff->flags |= flags | kCaffOwnsSelf;
    String_CopyTruncated(caff->nameBuffer, sizeof(caff->nameBuffer), name);
    caff->callback = callback;
    caff->allocContext = allocContext;
    *out = caff;
    return 0;
}

// 0x82A02588. 0 if the header is good; 1 bad magic, 2 bad version, 3 delta mismatch, 4 bad checksum.
uint32_t Caff_CheckHeader(Caff* caff)
{
    CaffHeader* header = caff->header;
    if (std::strncmp(header->magic, kCaffMagic, 4))
        return 1;
    if (std::strncmp(header->version, kCaffVersion, kCaffVersionLength))
        return 2;
    if (caff->deltaBase &&
        std::strncmp(header->version, reinterpret_cast<const char*>(caff->deltaBase->header) + 20,
                     kCaffVersionLength))
        return 3;

    uint32_t checksum = header->checksum;
    if (Caff_NeedsSwap(caff))
        Caff_Swap(&checksum, 4);
    header->checksum = 0;
    if (Caff_Checksum(header, sizeof(CaffHeader)) != checksum)
        return 4;
    header->checksum = checksum;
    return 0;
}

// 0x829FFBA0
void Caff_SwapHeader(Caff* caff)
{
    CaffHeader* header = caff->header;
    Caff_Swap(&header->headerSize, 4);
    Caff_Swap(&header->checksum, 4);
    Caff_Swap(&header->symbolNameCount, 4);
    Caff_Swap(&header->swapCount0, 4);
    Caff_Swap(&header->swapOffsetCount0, 4);
    Caff_Swap(&header->swapCount1, 4);
    Caff_Swap(&header->swapOffsetCount1, 4);
    Caff_Swap(&header->relocCount0, 4);
    Caff_Swap(&header->relocOffsetCount0, 4);
    Caff_Swap(&header->relocCount1, 4);
    Caff_Swap(&header->relocOffsetCount1, 4);
    Caff_Swap(&header->symbolCount, 4);
    Caff_Swap(&header->sectionCount, 1);
    Caff_Swap(&header->namesSize, 4);
    for (CaffStreamInfo& info : header->streams)
    {
        if (Caff_NeedsSwap(caff))
        {
            Caff_Swap(&info.fileSize, 4);
            Caff_Swap(&info.size, 4);
        }
    }
}

// 0x829FFDC0. Lays out and allocates the info and fixup streams; returns 1 on failure.
uint32_t Caff_AllocateStreams(Caff* caff)
{
    CaffHeader* header = caff->header;
    Caff* delta = caff->deltaBase;
    caff->streamIndex = 0;
    if (Caff_NeedsSwap(caff))
        Caff_SwapHeader(caff);

    uint32_t offset = AlignUp(header->headerSize, caff->alignment) - header->headerSize;
    for (uint32_t i = 0; i < kCaffStreamCount; ++i)
    {
        CaffStreamInfo& info = header->streams[i];
        if (!info.fileSize)
            break;
        caff->streamIndex = static_cast<uint8_t>(i);
        info.offset = offset;
        const uint32_t padded = AlignUp(info.size - offset, caff->alignment);
        info.paddedSize = padded;
        offset += padded - info.size;

        uint32_t allocSize;
        if (delta)
            CaffDelta_GetBlockSize(delta, i + 1, &allocSize);
        else
            allocSize = info.fileSize;

        if (!g_caffDataSectionType.allocate)
        {
            caff->errors |= kCaffErrorNoAllocator;
            return 1;
        }
        void* block = g_caffDataSectionType.allocate(caff->allocContext, allocSize + offset + kStreamPadding, 4);
        info.data = Caff_Address(block);
        if (!block)
            return 1;
        caff->flags |= kCaffOwnsStreams;
    }
    return 0;
}

// 0x82A01D30. Finds the section records and names; full also finds the symbols and fixup tables.
// swapped is set on the second pass, once everything is already in host order.
void Caff_ParseInfo(Caff* caff, bool full, bool swapped)
{
    CaffHeader* header = caff->header;
    uint8_t* info = Caff_Pointer(header->streams[0].data);
    if (caff->deltaBase && !full)
    {
        uint32_t skip;
        CaffDelta_GetBlockOffset(caff->deltaBase, 1, &skip);
        info += skip;
    }
    caff->sections = reinterpret_cast<CaffSection*>(info);
    caff->names = reinterpret_cast<char*>(info + sizeof(CaffSection) * header->sectionCount);

    const bool swap = Caff_NeedsSwap(caff) && !swapped;
    if (swap)
    {
        for (uint32_t i = 0; i < header->sectionCount; ++i)
        {
            CaffSection& section = caff->sections[i];
            Caff_Swap(&section.data, 4);
            Caff_Swap(&section.nameOffset, 4);
            Caff_Swap(&section.symbol, 4);
            Caff_Swap(&section.fileSize, 4);
            Caff_Swap(&section.size, 4);
        }
    }
    if (!full)
        return;

    uint8_t* cursor = reinterpret_cast<uint8_t*>(caff->names) + header->namesSize;
    caff->symbolNamesSize = LoadU32(cursor);
    if (swap)
        Caff_Swap(&caff->symbolNamesSize, 4);
    uint8_t* next;
    if (caff->symbolNamesSize)
    {
        caff->symbolNameOffsets = reinterpret_cast<uint32_t*>(cursor + 4);
        caff->symbolNames = cursor + 4 + 4 * header->symbolNameCount;
        next = caff->symbolNames + caff->symbolNamesSize;
    }
    else
    {
        next = cursor + 4;
        caff->symbolNames = nullptr;
        caff->symbolNameOffsets = nullptr;
    }

    caff->unk28 = LoadU32(next);
    if (swap)
        Caff_Swap(&caff->unk28, 4);
    uint8_t* after = next + 4;
    if (caff->unk28)
    {
        caff->unk2C = after;
        caff->symbols = reinterpret_cast<CaffSymbol*>(after + caff->unk28);
    }
    else
    {
        caff->unk2C = nullptr;
        caff->symbols = reinterpret_cast<CaffSymbol*>(after);
    }

    uint8_t* tables = Caff_Pointer(header->streams[1].data);
    caff->swaps[0].swaps = reinterpret_cast<CaffSwapRecord*>(tables);
    tables += sizeof(CaffSwapRecord) * header->swapCount0;
    caff->swaps[0].swapOffsets = reinterpret_cast<uint32_t*>(tables);
    tables += 4 * header->swapOffsetCount0;
    caff->swaps[1].swaps = reinterpret_cast<CaffSwapRecord*>(tables);
    tables += sizeof(CaffSwapRecord) * header->swapCount1;
    caff->swaps[1].swapOffsets = reinterpret_cast<uint32_t*>(tables);
    tables += 4 * header->swapOffsetCount1;
    caff->relocs0 = reinterpret_cast<CaffRelocRecord*>(tables);
    tables += sizeof(CaffRelocRecord) * header->relocCount0;
    caff->relocOffsets0 = reinterpret_cast<uint32_t*>(tables);
    tables += 4 * header->relocOffsetCount0;
    caff->relocs1 = reinterpret_cast<CaffRelocRecord*>(tables);
    tables += sizeof(CaffRelocRecord) * header->relocCount1;
    caff->relocOffsets1 = reinterpret_cast<uint32_t*>(tables);

    if (swap)
    {
        if (caff->symbolNameOffsets)
            SwapArray(caff->symbolNameOffsets, header->symbolNameCount);
        for (uint32_t i = 0; i < header->symbolCount; ++i)
        {
            CaffSymbol& symbol = caff->symbols[i];
            Caff_Swap(&symbol.id, 4);
            Caff_Swap(&symbol.section, 1);
            Caff_Swap(&symbol.size, 4);
            Caff_Swap(&symbol.address, 4);
        }
        SwapSwapRecords(caff->swaps[0].swaps, header->swapCount0);
        SwapArray(caff->swaps[0].swapOffsets, header->swapOffsetCount0);
        SwapSwapRecords(caff->swaps[1].swaps, header->swapCount1);
        SwapArray(caff->swaps[1].swapOffsets, header->swapOffsetCount1);
        SwapRelocRecords(caff->relocs0, header->relocCount0);
        SwapArray(caff->relocOffsets0, header->relocOffsetCount0);
        SwapRelocRecords(caff->relocs1, header->relocCount1);
        SwapArray(caff->relocOffsets1, header->relocOffsetCount1);
    }

    caff->sectionSymbolId = 0;
    for (uint32_t i = 0; i < header->sectionCount; ++i)
    {
        const uint32_t symbol = caff->sections[i].symbol;
        if (symbol)
        {
            caff->sectionSymbolId = SymbolAt(caff, symbol).id;
            break;
        }
    }
}

// 0x829FF5B0. Lays out and allocates every section through its type; returns 1 on failure.
uint32_t Caff_AllocateSections(Caff* caff, bool streamed)
{
    CaffHeader* header = caff->header;
    Caff* delta = caff->deltaBase;
    uint32_t result = 0;

    const CaffStreamInfo& last = header->streams[caff->streamIndex];
    uint32_t offset = last.paddedSize - last.size + last.offset;
    for (uint32_t i = 0; i < header->sectionCount; ++i)
    {
        CaffSection& section = caff->sections[i];
        section.offset = offset;
        const uint32_t padded = AlignUp(section.size - offset, caff->alignment);
        section.paddedSize = padded;
        offset += padded - section.size;

        uint32_t size = 0;
        if (delta)
            CaffDelta_GetBlockSize(delta, i + 3, &size);
        if (!size)
            size = section.fileSize;
        const uint32_t allocSize = (streamed ? 0 : offset + kStreamPadding) + size;

        CaffSectionType* type = nullptr;
        Bundle_FindSectionType(caff->names + section.nameOffset, &type);
        if (!type)
        {
            caff->errors |= kCaffErrorUnknownSection;
            result = 1;
            break;
        }
        const uint32_t alignment = 1u << section.alignmentLog2;
        void* block = type->allocate(caff->allocContext, allocSize, alignment);
        section.data = Caff_Address(block);
        if (!block)
        {
            result = 1;
            break;
        }
        caff->flags |= kCaffOwnsSections;
        section.dataPadding = AlignUp(section.data, alignment) - section.data;
    }

    caff->swapped[0] = 0;
    caff->swapped[1] = 0;
    caff->relocated[0] = 0;
    caff->relocated[1] = 0;
    caff->dataSection = Caff_FindSection(caff, ".data");
    return result;
}

// 0x829FF9F0. Trims the info stream to what was read.
void Caff_ShrinkInfo(Caff* caff)
{
    CaffStreamInfo& info = caff->header->streams[0];
    if (g_caffDataSectionType.shrink)
        info.data = Caff_Address(
            g_caffDataSectionType.shrink(caff->allocContext, Caff_Pointer(info.data), info.fileSize));
    if (!info.data)
        caff->errors |= kCaffErrorInfoAlloc;
}

// 0x829FFAD0. Trims each section to its data; the type must be registered.
void Caff_ShrinkSections(Caff* caff)
{
    for (uint32_t i = 0; i < caff->header->sectionCount; ++i)
    {
        CaffSection& section = caff->sections[i];
        CaffSectionType* type = nullptr;
        Bundle_FindSectionType(caff->names + section.nameOffset, &type);
        if (type->shrink)
        {
            const uint32_t size = section.dataPadding + section.fileSize;
            section.data = Caff_Address(type->shrink(caff->allocContext, Caff_Pointer(section.data), size));
            section.fileSize = size;
        }
        if (!section.data)
            caff->errors |= kCaffErrorSectionAlloc;
    }
}

// 0x82A023B0. Swaps the fields the records list, then every pointer the relocations list.
void Caff_SwapData(Caff* caff, const CaffSwapRecord* swaps, uint32_t swapCount, const uint32_t* swapOffsets,
                   const CaffRelocRecord* relocs, uint32_t relocCount, const uint32_t* relocOffsets)
{
    const uint32_t* offset = swapOffsets;
    for (uint32_t i = 0; i < swapCount; ++i)
    {
        const CaffSwapRecord& record = swaps[i];
        uint8_t* base = Caff_Pointer(Caff_SymbolBase(caff, record.symbol));
        for (uint32_t j = 0; j < record.count; ++j, ++offset)
        {
            for (uint32_t k = 0; k < record.elementCount; ++k)
                Caff_Swap(base + *offset + k * record.stride, record.elementSize);
        }
    }

    offset = relocOffsets;
    for (uint32_t i = 0; i < relocCount; ++i)
    {
        const CaffRelocRecord& record = relocs[i];
        uint8_t* base = Caff_Pointer(Caff_SymbolBase(caff, record.fromSymbol));
        for (uint32_t j = 0; j < record.count; ++j)
            Caff_Swap(base + *offset++, 4);
    }
}

// 0x82A024C8. Offsets into the target symbol become its absolute address; values out of range stay.
void Caff_RelocatePointers(Caff* caff, const CaffRelocRecord* relocs, uint32_t relocCount, const uint32_t* offsets)
{
    for (uint32_t i = 0; i < relocCount; ++i)
    {
        const CaffRelocRecord& record = relocs[i];
        uint8_t* from = Caff_Pointer(Caff_SymbolBase(caff, record.fromSymbol));
        const uint32_t to = Caff_SymbolBase(caff, record.toSymbol);
        const uint32_t fromSize = SymbolAt(caff, record.fromSymbol).size;
        const uint32_t toSize = SymbolAt(caff, record.toSymbol).size;
        for (uint32_t j = 0; j < record.count; ++j, ++offsets)
        {
            if (*offsets >= fromSize)
                continue;
            const uint32_t value = LoadU32(from + *offsets);
            if (value < toSize)
                StoreU32(from + *offsets, value + to);
        }
    }
}

// 0x82A026B0
void Caff_ApplyFixups(Caff* caff)
{
    CaffHeader* header = caff->header;
    for (uint32_t i = 0; i < header->symbolCount; ++i)
    {
        CaffSymbol& symbol = caff->symbols[i];
        const CaffSection& section = SectionAt(caff, symbol.section);
        symbol.address = section.data + section.dataPadding + symbol.address;
    }

    if (Caff_NeedsSwap(caff))
    {
        caff->swapped[0] = 1;
        caff->swapped[1] = 1;
        Caff_SwapData(caff, caff->swaps[0].swaps, header->swapCount0, caff->swaps[0].swapOffsets, caff->relocs0,
                      header->relocCount0, caff->relocOffsets0);
        Caff_SwapData(caff, caff->swaps[1].swaps, header->swapCount1, caff->swaps[1].swapOffsets, caff->relocs1,
                      header->relocCount1, caff->relocOffsets1);
    }

    caff->relocated[0] = 1;
    caff->relocated[1] = 1;
    Caff_RelocatePointers(caff, caff->relocs0, header->relocCount0, caff->relocOffsets0);
    Caff_RelocatePointers(caff, caff->relocs1, header->relocCount1, caff->relocOffsets1);
}

// 0x829FFA70
void Caff_FreeFixups(Caff* caff)
{
    CaffStreamInfo& fixups = caff->header->streams[1];
    if (fixups.data)
        g_caffDataSectionType.free(caff->allocContext, Caff_Pointer(fixups.data));
    std::memset(&fixups, 0, sizeof(fixups));
}

// 0x829FF298
void Caff_CountSymbols(Caff* caff)
{
    if (Caff_IsLoaded(caff))
        caff->symbolCount = caff->header->symbolCount;
}

// 0x82A00F90. The 1-based symbol's address; symbol 0 reads before the table, as the original does.
uint32_t Caff_SymbolBase(const Caff* caff, uint32_t symbol)
{
    if (symbol > caff->header->symbolCount)
        return 0;
    return LoadU32(reinterpret_cast<const uint8_t*>(caff->symbols) + sizeof(CaffSymbol) * symbol - 10);
}

// 0x82A00F00
uint8_t Caff_FindSection(const Caff* caff, const char* name)
{
    const uint32_t count = caff->header->sectionCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        const char* sectionName = caff->names + caff->sections[i].nameOffset;
        if (*sectionName && !std::strcmp(sectionName, name))
            return static_cast<uint8_t>(i + 1);
    }
    return 0;
}

// 0x829FF2D8
uint32_t Caff_SectionSize(const Caff* caff, const char* name)
{
    const uint8_t index = Caff_FindSection(caff, name);
    return index ? SectionAt(caff, index).fileSize : 0;
}

// 0x829FF110. Looks in .data only; ids from the section's own symbol up are shifted past it.
void Caff_FindSymbolRecord(const Caff* caff, uint32_t id, CaffSymbol** out)
{
    if (caff->sectionSymbolId && id >= caff->sectionSymbolId)
        ++id;

    *out = nullptr;
    if (!Caff_IsLoaded(caff))
        return;
    for (uint32_t i = 0; i < caff->header->symbolCount; ++i)
    {
        CaffSymbol& symbol = caff->symbols[i];
        if (symbol.id == id && symbol.section == caff->dataSection)
        {
            *out = &symbol;
            return;
        }
    }
}

// 0x829FF1A8
void Caff_SymbolAddress(const Caff* caff, uint32_t id, void** out)
{
    CaffSymbol* symbol = nullptr;
    Caff_FindSymbolRecord(caff, id, &symbol);
    *out = symbol ? Caff_Pointer(symbol->address) : nullptr;
}

// 0x829FF0B0. The section's own symbol isn't counted.
uint32_t Caff_SymbolCount(const Caff* caff)
{
    if (!Caff_IsLoaded(caff))
        return 0;
    return caff->header->symbolNameCount - (caff->sectionSymbolId ? 1 : 0);
}

// 0x829FF1F8
void Caff_SymbolInfo(const Caff* caff, uint32_t id, CaffSymbolInfo* out)
{
    CaffSymbol* symbol = nullptr;
    Caff_FindSymbolRecord(caff, id, &symbol);
    if (!symbol)
    {
        *out = {};
        return;
    }

    out->address = Caff_Pointer(symbol->address);
    out->size = symbol->size;
    out->name = nullptr;
    if (caff->symbolNamesSize)
    {
        if (caff->sectionSymbolId && id >= caff->sectionSymbolId)
            ++id;
        out->name = reinterpret_cast<const char*>(caff->symbolNames + caff->symbolNameOffsets[id - 1]);
    }
}

// 0x82A00EB0. The Xbox zeroes byte 4 for a strcmp and puts it back; a 4-byte compare is the same test.
bool Caff_HasCaffMagic(const void* data)
{
    return std::memcmp(data, kCaffMagic, 4) == 0;
}

// 0x829FF4D8
void Caff_FreeDataBlock(void* context, void* block)
{
    g_caffDataSectionType.free(context, block);
}

// 0x82A010C0
void Caff_ReleaseDelta(Caff* caff)
{
    Caff* delta = caff->deltaBase;
    if (!delta)
        return;
    if (delta->flags & kCaffFreeDelta)
        Caff_FreeDataBlock(delta->allocContext, delta);
    caff->deltaBase = nullptr;
}

// 0x829FFCA8
void Caff_Free(Caff* caff)
{
    if (!caff)
        return;
    Caff_ReleaseDelta(caff);

    if (caff->flags & kCaffOwnsSections)
    {
        for (uint32_t i = 0; i < caff->header->sectionCount; ++i)
        {
            const CaffSection& section = caff->sections[i];
            if (!section.data)
                continue;
            CaffSectionType* type = nullptr;
            Bundle_FindSectionType(caff->names + section.nameOffset, &type);
            if (type)
                type->free(caff->allocContext, Caff_Pointer(section.data));
        }
    }

    if (caff->flags & kCaffOwnsStreams)
    {
        const CaffHeader* header = caff->header;
        g_caffDataSectionType.free(caff->allocContext, Caff_Pointer(header->streams[0].data));
        if (header->streams[1].data)
            g_caffDataSectionType.free(caff->allocContext, Caff_Pointer(header->streams[1].data));
    }

    if (caff->flags & kCaffOwnsSelf)
        g_caffDataSectionType.free(caff->allocContext, caff);
}

// 0x82A00E50. Returns the load's errors; with the synchronous host it has finished by then.
uint32_t Caff_Load(const char* name, CaffCallback callback, void* allocContext, Caff** out, uint32_t alignment)
{
    ++g_caffLoadsInFlight;
    const uint32_t flags = g_caffHost.readAndExpand && alignment <= 1 ? kCaffAlignedReads : 0;
    return Caff_LoadBegin(name, callback, allocContext, out, flags, alignment ? alignment : 1, false);
}

// 0x82A00CF0. reuse keeps *out when it already has a delta base. The Xbox first asks a hook at 0x82DA8BE4
// for Caff::hostSource; nothing ever sets the hook.
uint32_t Caff_LoadBegin(const char* name, CaffCallback callback, void* allocContext, Caff** out, uint32_t flags,
                        uint32_t alignment, bool reuse)
{
    Caff* caff = reuse ? *out : nullptr;
    if (Caff_CreateForStream(name, callback, allocContext, &caff, flags, alignment))
        return Caff_EndFailedLoad(caff, callback);
    *out = caff;
    caff->hostSource = 0;
    const uint32_t status = g_caffHost.open ? g_caffHost.open(HostSource(caff), caff->name) : 0;
    return Caff_LoadReadHeader(caff, status);
}

// 0x829FFF50. Ends a failed load: frees the Caff and reports its errors, or kCaffErrorNoCaff without one.
// The port counts the load out without a Caff too, and doesn't run close twice; the Xbox does neither.
uint32_t Caff_EndFailedLoad(Caff* caff, CaffCallback callback)
{
    uint32_t errors = kCaffErrorNoCaff;
    uintptr_t source = 0;
    if (caff)
    {
        errors = caff->errors;
        source = HostSource(caff);
        if (!(errors & kCaffErrorOpen) && !(caff->flags & kCaffHostEnded) && g_caffHost.close &&
            g_caffHost.close(AllocContext(caff)))
            errors |= kCaffErrorClose;
        Caff_Free(caff);
    }
    --g_caffLoadsInFlight;
    if (callback)
        callback(nullptr, reinterpret_cast<void*>(source), errors);
    return errors;
}

// 0x82A00C18
uint32_t Caff_LoadReadHeader(Caff* caff, uint32_t status)
{
    if (status)
        caff->errors |= kCaffErrorOpen;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);

    const uint32_t offset = caff->readOffset;
    const uint32_t size = AlignUp(static_cast<uint32_t>(sizeof(CaffHeader)), caff->alignment);
    caff->readOffset += size;
    return Caff_LoadOnHeaderRead(caff, g_caffHost.read(HostSource(caff), offset, size, caff->header));
}

// 0x82A00B30. A "CAFD" file is a delta, which goes on to load the Caff it patches.
uint32_t Caff_LoadOnHeaderRead(Caff* caff, uint32_t status)
{
    if (status)
        caff->errors |= kCaffErrorHeaderRead;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);

    caff->flags |= kCaffHeaderRead;
    if (!std::strncmp(caff->header->magic, kCaffMagic, 4))
        return Caff_LoadReadStreams(caff);
    if (!std::strncmp(caff->header->magic, kCaffDeltaMagic, 4))
        return Caff_LoadOnDeltaHeader(caff);
    caff->errors |= kCaffErrorBadHeader;
    return Caff_EndFailedLoad(caff, caff->callback);
}

// 0x82A008D8. A part smaller than its fileSize is read near the end of its block, unless the host reads in place.
// The last read's step may free the Caff, so the loop stops there; the Xbox reads the freed header once more.
uint32_t Caff_LoadReadStreams(Caff* caff)
{
    Caff* delta = caff->deltaBase;
    if (Caff_CheckHeader(caff))
        caff->errors |= kCaffErrorBadHeader;
    else
        caff->flags |= kCaffHeaderChecked;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);
    if (Caff_AllocateStreams(caff))
    {
        caff->errors |= kCaffErrorInfoAlloc;
        return Caff_EndFailedLoad(caff, caff->callback);
    }

    CaffHeader* header = caff->header;
    caff->pendingStreams = 0;
    for (const CaffStreamInfo& info : header->streams)
    {
        if (info.paddedSize)
            ++caff->pendingStreams;
    }
    if (!caff->pendingStreams)
    {
        caff->pendingStreams = 1;
        return Caff_LoadOnStreamsRead(caff, 0);
    }

    uint32_t reads = caff->pendingStreams;
    for (uint32_t i = 0; i < kCaffStreamCount; ++i)
    {
        const CaffStreamInfo& info = header->streams[i];
        const uint32_t size = info.paddedSize;
        if (!size)
            continue;
        const bool inPlace = (caff->flags & kCaffAlignedReads) && info.size < info.fileSize;
        const uint32_t offset = caff->readOffset;
        uint32_t dest = info.data + info.offset + DeltaOffset(delta, i + 1);
        if (info.size < info.fileSize && !inPlace)
            dest = TailAddress(dest, info.fileSize, info.size);
        caff->readOffset += size;
        const uint32_t result =
            Caff_LoadOnStreamsRead(caff, HostRead(caff, inPlace, offset, size, dest, info.fileSize));
        if (!--reads)
            return result;
    }
    return 0;
}

// 0x82A006C8. Runs the host's expand on each stream read smaller than its fileSize.
uint32_t Caff_LoadOnStreamsRead(Caff* caff, uint32_t status)
{
    Caff* delta = caff->deltaBase;
    if (status)
        caff->errors |= kCaffErrorStreamRead;
    if (--caff->pendingStreams)
        return caff->errors;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);

    caff->flags |= kCaffStreamsRead;
    Caff_MoveStreamStarts(caff);

    CaffHeader* header = caff->header;
    caff->pendingStreams = 0;
    if (header->compressed)
    {
        for (const CaffStreamInfo& info : header->streams)
        {
            if (info.size < info.fileSize)
                ++caff->pendingStreams;
        }
    }
    if (!caff->pendingStreams || (caff->flags & kCaffAlignedReads))
    {
        ++caff->pendingStreams;
        return Caff_LoadReadSections(caff, 0);
    }

    uint32_t steps = caff->pendingStreams;
    for (uint32_t i = 0; i < kCaffStreamCount; ++i)
    {
        const CaffStreamInfo& info = header->streams[i];
        if (info.size >= info.fileSize)
            continue;
        const uint32_t deltaOffset = DeltaOffset(delta, i + 1);
        const uint32_t from =
            TailAddress(info.data + info.offset, info.fileSize, info.size) - info.offset + deltaOffset;
        const uint32_t to = info.data + deltaOffset;
        const uint32_t expandStatus =
            g_caffHost.expand ? g_caffHost.expand(AllocContext(caff), from, info.size, to, info.fileSize) : 0;
        const uint32_t result = Caff_LoadReadSections(caff, expandStatus);
        if (!--steps)
            return result;
    }
    return 0;
}

// 0x829FF758. Each stream's first offset bytes came with the read before it, at the end of the header or of
// the previous stream; this moves them to the stream's start.
void Caff_MoveStreamStarts(Caff* caff)
{
    Caff* delta = caff->deltaBase;
    CaffHeader* header = caff->header;
    const CaffStreamInfo* previous = nullptr;
    for (uint32_t i = 0; i < kCaffStreamCount; ++i)
    {
        const CaffStreamInfo& info = header->streams[i];
        if (info.offset)
        {
            uint32_t dest = info.data + DeltaOffset(delta, i + 1);
            if (info.size < info.fileSize)
                dest = TailAddress(dest + info.offset, info.fileSize, info.size) - info.offset;

            const uint8_t* source;
            if (previous)
                source = Caff_Pointer(ReadEnd(previous->data + DeltaOffset(delta, i), previous->fileSize,
                                              previous->size, previous->offset));
            else
                source = reinterpret_cast<const uint8_t*>(header) + header->headerSize;
            std::memcpy(Caff_Pointer(dest), source, info.offset);
        }
        previous = &info;
    }
}

// 0x82A00420
uint32_t Caff_LoadReadSections(Caff* caff, uint32_t status)
{
    Caff* delta = caff->deltaBase;
    if (status)
        caff->errors |= kCaffErrorStreamExpand;
    if (--caff->pendingStreams)
        return caff->errors;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);

    caff->flags |= kCaffStreamsFinished;
    Caff_ParseInfo(caff, delta == nullptr, false);
    if (Caff_AllocateSections(caff, false))
    {
        caff->errors |= kCaffErrorSectionAlloc;
        return Caff_EndFailedLoad(caff, caff->callback);
    }

    CaffHeader* header = caff->header;
    caff->pendingSections = 0;
    for (uint32_t i = 0; i < header->sectionCount; ++i)
    {
        if (caff->sections[i].paddedSize)
            ++caff->pendingSections;
    }
    if (!caff->pendingSections)
    {
        caff->pendingSections = 1;
        return Caff_LoadOnSectionsRead(caff, 0);
    }

    // As in Caff_LoadReadStreams, the loop stops at the last read.
    uint32_t reads = caff->pendingSections;
    for (uint32_t i = 0; i < header->sectionCount; ++i)
    {
        const CaffSection& section = caff->sections[i];
        const uint32_t size = section.paddedSize;
        if (!size)
            continue;
        const bool inPlace = (caff->flags & kCaffAlignedReads) && section.size < section.fileSize;
        const uint32_t offset = caff->readOffset;
        uint32_t dest = section.offset + section.dataPadding + section.data + DeltaOffset(delta, i + 3);
        if (section.size < section.fileSize && !inPlace)
            dest = TailAddress(dest, section.fileSize, section.size);
        caff->readOffset += size;
        const uint32_t result =
            Caff_LoadOnSectionsRead(caff, HostRead(caff, inPlace, offset, size, dest, section.fileSize));
        if (!--reads)
            return result;
    }
    return 0;
}

// 0x82A001D8. Runs the host's expand on each section read smaller than its fileSize.
uint32_t Caff_LoadOnSectionsRead(Caff* caff, uint32_t status)
{
    Caff* delta = caff->deltaBase;
    if (status)
        caff->errors |= kCaffErrorSectionRead;
    if (--caff->pendingSections)
        return caff->errors;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);

    caff->flags |= kCaffSectionsRead;
    Caff_MoveSectionStarts(caff);

    CaffHeader* header = caff->header;
    caff->pendingSections = 0;
    if (header->compressed)
    {
        for (uint32_t i = 0; i < header->sectionCount; ++i)
        {
            if (caff->sections[i].size < caff->sections[i].fileSize)
                ++caff->pendingSections;
        }
    }
    if (!caff->pendingSections || (caff->flags & kCaffAlignedReads))
    {
        ++caff->pendingSections;
        return Caff_LoadFinish(caff, 0);
    }

    uint32_t steps = caff->pendingSections;
    for (uint32_t i = 0; i < header->sectionCount; ++i)
    {
        const CaffSection& section = caff->sections[i];
        if (section.size >= section.fileSize)
            continue;
        const uint32_t deltaOffset = DeltaOffset(delta, i + 3);
        const uint32_t data = section.data + section.dataPadding;
        const uint32_t from =
            TailAddress(data + section.offset, section.fileSize, section.size) - section.offset + deltaOffset;
        const uint32_t expandStatus = g_caffHost.expand ? g_caffHost.expand(AllocContext(caff), from, section.size,
                                                                         data + deltaOffset, section.fileSize)
                                                      : 0;
        const uint32_t result = Caff_LoadFinish(caff, expandStatus);
        if (!--steps)
            return result;
    }
    return 0;
}

// 0x829FF888. As Caff_MoveStreamStarts, for the sections; the first takes its bytes from the last stream.
void Caff_MoveSectionStarts(Caff* caff)
{
    Caff* delta = caff->deltaBase;
    CaffHeader* header = caff->header;
    const CaffSection* previous = nullptr;
    for (uint32_t i = 0; i < header->sectionCount; ++i)
    {
        const CaffSection& section = caff->sections[i];
        if (section.offset)
        {
            uint32_t dest = section.dataPadding + section.data + DeltaOffset(delta, i + 3);
            if (section.size < section.fileSize)
                dest = TailAddress(dest + section.offset, section.fileSize, section.size) - section.offset;

            uint32_t source;
            if (previous)
            {
                source = ReadEnd(previous->dataPadding + previous->data + DeltaOffset(delta, i + 2),
                                 previous->fileSize, previous->size, previous->offset);
            }
            else
            {
                const CaffStreamInfo& last = header->streams[caff->streamIndex];
                source = ReadEnd(last.data + DeltaOffset(delta, i + 2), last.fileSize, last.size, last.offset);
            }
            std::memcpy(Caff_Pointer(dest), Caff_Pointer(source), section.offset);
        }
        previous = &section;
    }
}

// 0x82A00048. The Xbox counts a load failing here out twice and goes on after a failed patch; the port doesn't.
uint32_t Caff_LoadFinish(Caff* caff, uint32_t status)
{
    if (status)
        caff->errors |= kCaffErrorSectionExpand;
    if (--caff->pendingSections)
        return caff->errors;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);

    caff->flags |= kCaffSectionsFinished;
    if (caff->deltaBase && CaffDelta_Apply(caff))
        return Caff_EndFailedLoad(caff, caff->callback);
    Caff_ShrinkInfo(caff);
    Caff_ParseInfo(caff, true, true);
    Caff_ShrinkSections(caff);
    Caff_ApplyFixups(caff);
    Caff_FreeFixups(caff);
    if (g_caffHost.close && g_caffHost.close(AllocContext(caff)))
        caff->errors |= kCaffErrorClose;
    caff->flags |= kCaffHostEnded;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);
    --g_caffLoadsInFlight;

    caff->flags |= kCaffLoaded | kCaffWholeFileLoaded;
    Caff_CountSymbols(caff);
    Caff_ReleaseDelta(caff);
    if (caff->callback)
        caff->callback(caff, caff->allocContext, caff->errors);
    return caff->errors;
}

// 0x82A01A90. Moves the delta's header and the info that came with it into a delta Caff, then reads the rest.
// The header read stands in for AlignUp(59) bytes here, though it read AlignUp(120); both match from 128 up.
uint32_t Caff_LoadOnDeltaHeader(Caff* caff)
{
    auto* header = reinterpret_cast<CaffDeltaHeader*>(caff->header);
    if (std::strncmp(header->magic, kCaffDeltaMagic, 4) ||
        std::strncmp(header->version, kCaffDeltaVersion, kDeltaVersionLength))
        caff->errors |= kCaffErrorBadDelta;
    else
        caff->flags |= kCaffDeltaHeaderChecked;
    if (caff->errors)
        return Caff_EndFailedLoad(caff, caff->callback);

    if (DeltaNeedsSwap(header))
    {
        Caff_Swap(&header->infoFullSize, 4);
        Caff_Swap(&header->infoSize, 4);
        Caff_Swap(&header->recordCount, 4);
        Caff_Swap(&header->unk30, 4);
        Caff_Swap(&header->patchSize, 4);
    }

    const uint32_t headerSize = static_cast<uint32_t>(sizeof(CaffDeltaHeader));
    const uint32_t alignment = caff->alignment;
    const int32_t left = static_cast<int32_t>(header->infoSize - AlignUp(headerSize, alignment) + headerSize);
    const uint32_t toRead = left > 0 ? static_cast<uint32_t>(left) : 0;
    const uint32_t inHand = header->infoSize - toRead;
    const uint32_t extra = AlignUp(toRead, alignment) - toRead + header->infoFullSize + kDeltaPadding + 8;
    if (Caff_CreateForDelta(caff, extra, caff, &caff->deltaBase))
    {
        caff->errors |= kCaffErrorDeltaAlloc;
        return Caff_EndFailedLoad(caff, caff->callback);
    }

    // The Caff starts over for the patched file. The port keeps kCaffOwnsSelf, which the Xbox drops and so leaks it.
    Caff* delta = caff->deltaBase;
    delta->deltaInHand = inHand;
    delta->alignment = caff->alignment;
    delta->readOffset = caff->readOffset;
    caff->readOffset = 0;
    caff->errors = 0;
    caff->flags = kCaffOwnsSelf | (delta->flags & kCaffAlignedReads);

    auto* info = reinterpret_cast<uint8_t*>(delta->deltaHeader);
    std::memcpy(info, header, headerSize);
    uint8_t* dest = info + headerSize;
    if (header->compressed && header->infoSize < header->infoFullSize)
        dest += header->infoFullSize - header->infoSize + kDeltaPadding;
    std::memcpy(dest, reinterpret_cast<const uint8_t*>(header) + headerSize, inHand);

    if (!toRead)
        return Caff_LoadOnDeltaInfoRead(delta, 0);
    const uint32_t offset = delta->readOffset;
    delta->readOffset += toRead;
    const uint32_t status =
        g_caffHost.read(AllocContext(caff), offset, AlignUp(toRead, caff->alignment), dest + inHand);
    return Caff_LoadOnDeltaInfoRead(delta, status);
}

// 0x82A00FD0. size is what the info needs past its header. The delta gets the Caff's errors, flags and callback.
// The Xbox takes the allocation context from base->hostSource, which is never set; the port uses the host source.
uint32_t Caff_CreateForDelta(Caff* caff, uint32_t size, Caff* base, Caff** out)
{
    *out = nullptr;
    const uint32_t blockSize = static_cast<uint32_t>(sizeof(Caff) + sizeof(CaffDeltaHeader)) + size;
    auto* delta = static_cast<Caff*>(Caff_AllocateZeroed(caff->allocContext, blockSize));
    if (!delta)
        return 1;

    caff->flags |= kCaffFreeDelta;
    delta->deltaBase = base;
    delta->deltaInHand = 0;
    delta->alignment = 0;
    delta->readOffset = 0;
    delta->errors = caff->errors;
    delta->flags = caff->flags;
    delta->callback = caff->callback;
    delta->allocContext = reinterpret_cast<void*>(HostSource(base));
    delta->name = delta->nameBuffer;
    String_CopyTruncated(delta->nameBuffer, sizeof(delta->nameBuffer), caff->name);
    delta->deltaHeader = reinterpret_cast<CaffDeltaHeader*>(delta + 1);
    *out = delta;
    return 0;
}

// 0x82A01990. Expands a compressed info in place.
uint32_t Caff_LoadOnDeltaInfoRead(Caff* delta, uint32_t status)
{
    if (status)
        delta->errors |= kCaffErrorDeltaInfoRead;
    if (delta->errors)
        return FailDelta(delta);

    delta->flags |= kCaffDeltaInfoRead;
    const CaffDeltaHeader* header = delta->deltaHeader;
    uint32_t expandStatus = 0;
    if (header->compressed && header->infoSize < header->infoFullSize && g_caffHost.expand)
    {
        const uint32_t info = Caff_Address(header) + static_cast<uint32_t>(sizeof(CaffDeltaHeader));
        const uint32_t from = info + header->infoFullSize - header->infoSize + kDeltaPadding;
        expandStatus =
            g_caffHost.expand(AllocContext(delta), from, header->infoSize, info, header->infoFullSize);
    }
    return Caff_LoadDeltaBase(delta, expandStatus);
}

// 0x82A01850. With the delta read, loads the Caff it patches through the same Caff, from the start of the source.
// The Xbox counts the load out here as well as when the patched Caff finishes; the port only does the latter.
uint32_t Caff_LoadDeltaBase(Caff* delta, uint32_t status)
{
    if (status)
        delta->errors |= kCaffErrorDeltaExpand;
    if (delta->errors)
        return FailDelta(delta);

    delta->flags |= kCaffDeltaParsed;
    CaffDelta_ParseInfo(delta);
    if (g_caffHost.close && g_caffHost.close(AllocContext(delta)))
        delta->errors |= kCaffErrorClose;
    delta->flags |= kCaffHostEnded;
    if (delta->errors)
        return FailDelta(delta);

    delta->flags |= kCaffLoaded | kCaffWholeFileLoaded;
    Caff* base = delta->deltaBase;
    base->hostSource = 0;
    return Caff_LoadBegin(base->name, base->callback, base->allocContext, &delta->deltaBase, base->flags,
                          base->alignment, true);
}

// 0x82A01740. Finds the section map, the saved addresses, the records, the patch data and the names.
void CaffDelta_ParseInfo(Caff* delta)
{
    CaffDeltaHeader* header = delta->deltaHeader;
    uint8_t* info = reinterpret_cast<uint8_t*>(header) + sizeof(CaffDeltaHeader);
    delta->deltaSectionMap = info;
    delta->deltaAddresses = info + header->sectionCount;
    delta->deltaRecords =
        reinterpret_cast<CaffDeltaRecord*>(delta->deltaAddresses + 4 * (header->sectionCount + kFirstSectionRecord));
    delta->deltaPatches = reinterpret_cast<uint8_t*>(delta->deltaRecords + header->recordCount);
    delta->deltaNames = delta->deltaPatches + header->patchSize;

    for (uint32_t i = 0; i < header->recordCount; ++i)
    {
        CaffDeltaRecord& record = delta->deltaRecords[i];
        if (DeltaNeedsSwap(header))
        {
            Caff_Swap(&record.name, 4);
            Caff_Swap(&record.baseSize, 4);
            Caff_Swap(&record.size, 4);
            Caff_Swap(&record.dataSize, 4);
            Caff_Swap(&record.data, 4);
            Caff_Swap(&record.offset, 4);
        }
        record.name += Caff_Address(delta->deltaNames);
        record.data += Caff_Address(delta->deltaPatches);
    }
}

namespace
{
// The record for part index: 0 the header, 1 and 2 the streams, 3 on the old sections through the map.
// Null for an old section the delta drops.
const CaffDeltaRecord* DeltaRecordFor(const Caff* delta, uint32_t index)
{
    if (index >= kFirstSectionRecord)
    {
        const uint8_t mapped = delta->deltaSectionMap[index - kFirstSectionRecord];
        if (!mapped)
            return nullptr;
        index = mapped + 2;
    }
    return &delta->deltaRecords[index];
}
} // namespace

// 0x82A01118. The block a part of the patched Caff needs: room for the old contents at the offset and the new.
void CaffDelta_GetBlockSize(const Caff* delta, uint32_t index, uint32_t* out)
{
    const CaffDeltaRecord* record = DeltaRecordFor(delta, index);
    if (!record)
        *out = 0;
    else if (record->type != kCaffDeltaKeep)
        *out = record->offset + std::max(record->baseSize, record->size);
    else
        *out = record->baseSize;
}

// 0x82A01180. How far into its block a part of the patched Caff is read.
void CaffDelta_GetBlockOffset(const Caff* delta, uint32_t index, uint32_t* out)
{
    const CaffDeltaRecord* record = DeltaRecordFor(delta, index);
    *out = record ? record->offset : 0;
}

// 0x82A014C0. Saves where the old parts are, frees the dropped sections, then patches the header and every part.
// Returns 1 when a new part can't be allocated.
uint32_t CaffDelta_Apply(Caff* caff)
{
    Caff* delta = caff->deltaBase;
    CaffHeader* header = caff->header;
    uint8_t* addresses = delta->deltaAddresses;
    StoreU32(addresses, Caff_Address(header));
    for (uint32_t i = 0; i < kCaffStreamCount; ++i)
        StoreU32(addresses + 4 * (1 + i), header->streams[i].data);
    for (uint32_t i = 0; i < header->sectionCount; ++i)
        StoreU32(addresses + 4 * (kFirstSectionRecord + i), caff->sections[i].data);

    for (uint32_t i = 0; i < delta->deltaHeader->sectionCount; ++i)
    {
        if (delta->deltaSectionMap[i])
            continue;
        const CaffSection& section = caff->sections[i];
        CaffSectionType* type = nullptr;
        Bundle_FindSectionType(caff->names + section.nameOffset, &type);
        if (type)
            type->free(caff->allocContext, Caff_Pointer(section.data));
    }

    // The section records go back to the file's order, for the new info's parse to swap again.
    for (uint32_t i = 0; i < header->sectionCount; ++i)
    {
        CaffSection& section = caff->sections[i];
        section.offset = 0;
        section.paddedSize = 0;
        section.data = 0;
        if (Caff_NeedsSwap(caff))
        {
            Caff_Swap(&section.data, 4);
            Caff_Swap(&section.nameOffset, 4);
            Caff_Swap(&section.symbol, 4);
            Caff_Swap(&section.fileSize, 4);
            Caff_Swap(&section.size, 4);
        }
    }
    for (CaffStreamInfo& info : header->streams)
    {
        info.data = 0;
        info.offset = 0;
        info.paddedSize = 0;
    }

    // The Xbox swaps the old header back to the file's order first and leaves it so when the delta keeps it.
    const CaffDeltaRecord& headerRecord = delta->deltaRecords[kHeaderRecord];
    if (headerRecord.type == kCaffDeltaNew)
    {
        std::memcpy(header, Caff_Pointer(headerRecord.data), headerRecord.dataSize);
        if (Caff_NeedsSwap(caff))
            Caff_SwapHeader(caff);
    }

    for (uint32_t i = 0; i < kCaffStreamCount; ++i)
        header->streams[i].data = LoadU32(addresses + 4 * (1 + i));
    if (const uint32_t result = CaffDelta_ApplyToStreams(caff))
        return result;
    CaffDelta_ApplyToSections(caff);
    return 0;
}

// 0x82A011B8. Patches the info and fixup streams, then parses the new info and gives each kept section its data.
uint32_t CaffDelta_ApplyToStreams(Caff* caff)
{
    Caff* delta = caff->deltaBase;
    for (uint32_t i = 0; i < kCaffStreamCount; ++i)
    {
        const CaffDeltaRecord& record = delta->deltaRecords[1 + i];
        CaffStreamInfo& info = caff->header->streams[i];
        switch (record.type)
        {
        case kCaffDeltaNew:
            if (!info.data)
            {
                info.data = Caff_Address(Caff_AllocateZeroed(caff->allocContext, record.dataSize));
                if (!info.data)
                {
                    caff->errors |= kCaffErrorInfoAlloc;
                    return 1;
                }
            }
            std::memcpy(Caff_Pointer(info.data), Caff_Pointer(record.data), record.dataSize);
            break;
        case kCaffDeltaPatch:
            CaffPatch_Apply(Caff_Pointer(info.data + DeltaOffset(delta, 1 + i)), record.baseSize,
                          Caff_Pointer(info.data), record.size, Caff_Pointer(record.data), record.dataSize);
            break;
        case kCaffDeltaRemove:
            Caff_FreeDataBlock(caff->allocContext, Caff_Pointer(info.data));
            info.data = 0;
            break;
        default:
            break;
        }
    }

    Caff_ParseInfo(caff, true, false);
    for (uint32_t i = 0; i < delta->deltaHeader->sectionCount; ++i)
    {
        const uint8_t mapped = delta->deltaSectionMap[i];
        if (mapped)
            caff->sections[mapped - 1].data = LoadU32(delta->deltaAddresses + 4 * (kFirstSectionRecord + i));
    }
    return 0;
}

// 0x82A01340. Patches each new section; a section that is new gets a block when it has none.
// Returns 1 when that fails.
uint32_t CaffDelta_ApplyToSections(Caff* caff)
{
    Caff* delta = caff->deltaBase;
    for (uint32_t i = 0; i < caff->header->sectionCount; ++i)
    {
        const CaffDeltaRecord& record = delta->deltaRecords[kFirstSectionRecord + i];
        CaffSection& section = caff->sections[i];
        if (record.type == kCaffDeltaNew)
        {
            if (!section.data)
            {
                CaffSectionType* type = nullptr;
                Bundle_FindSectionType(reinterpret_cast<const char*>(Caff_Pointer(record.name)), &type);
                if (!type)
                {
                    caff->errors |= kCaffErrorUnknownSection;
                    return 1;
                }
                const uint32_t alignment = 1u << section.alignmentLog2;
                void* block = type->allocate(caff->allocContext, record.dataSize, alignment);
                section.data = Caff_Address(block);
                if (!block)
                {
                    caff->errors |= kCaffErrorSectionAlloc;
                    return 1;
                }
                section.dataPadding = AlignUp(section.data, alignment) - section.data;
            }
            std::memcpy(Caff_Pointer(section.data + section.dataPadding), Caff_Pointer(record.data),
                        record.dataSize);
        }
        else if (record.type == kCaffDeltaPatch)
        {
            const uint32_t data = section.dataPadding + section.data;
            CaffPatch_Apply(Caff_Pointer(data + DeltaOffset(delta, kFirstSectionRecord + i)), record.baseSize,
                          Caff_Pointer(data), record.size, Caff_Pointer(record.data), record.dataSize);
        }
    }
    return 0;
}

// 0x82BC7F40. Four little-endian bytes, the top bit a sign.
int32_t CaffPatch_ReadInt(const uint8_t* bytes)
{
    int32_t value = bytes[3] & 0x7F;
    for (int i = 2; i >= 0; --i)
        value = (value << 8) + bytes[i];
    return (bytes[3] & 0x80) ? -value : value;
}

// 0x82BC7E58. Builds dest from source with the patch's operations: copy old bytes, skip them, or put in new ones.
// The patch starts with three counts, decoded in place; the sizes aren't read.
void CaffPatch_Apply(const uint8_t* source, uint32_t, uint8_t* dest, uint32_t, uint8_t* patch, uint32_t)
{
    for (uint32_t i = 0; i < 3; ++i)
        StoreU32(patch + 4 * i, static_cast<uint32_t>(CaffPatch_ReadInt(patch + 4 * i)));
    const int32_t count = static_cast<int32_t>(LoadU32(patch));
    const uint8_t* operation = patch + 12;
    const uint8_t* inserts = operation + 5 * count;

    uint32_t read = 0;
    uint32_t written = 0;
    uint32_t inserted = 0;
    for (int32_t i = 0; i < count; ++i, operation += 5)
    {
        const uint32_t length = static_cast<uint32_t>(CaffPatch_ReadInt(operation + 1));
        switch (operation[0])
        {
        case 0: // copy
            std::memmove(dest + written, source + read, length);
            written += length;
            read += length;
            break;
        case 1: // replace
            read += length;
            [[fallthrough]];
        case 2: // insert
            std::memcpy(dest + written, inserts + inserted, length);
            written += length;
            inserted += length;
            break;
        case 3: // skip
            read += length;
            break;
        default:
            break;
        }
    }
}

// 0x829FF328
void Bundle_FindSectionType(const char* name, CaffSectionType** out)
{
    *out = nullptr;
    for (uint32_t i = 0; i < g_caffSectionTypeCount; ++i)
    {
        if (!std::strcmp(g_caffSectionTypes[i].name, name))
        {
            *out = &g_caffSectionTypes[i];
            return;
        }
    }
}

// 0x829FF3B0. Registering ".data" also sets the allocator Caff uses for itself and its streams.
void Bundle_RegisterSectionType(const char* name, void* (*allocate)(void*, uint32_t, uint32_t),
                                void (*free)(void*, void*), void* (*shrink)(void*, void*, uint32_t))
{
    CaffSectionType* type = nullptr;
    Bundle_FindSectionType(name, &type);
    if (!type)
    {
        type = &g_caffSectionTypes[g_caffSectionTypeCount++];
        String_CopyTruncated(type->name, sizeof(type->name), name);
    }
    type->allocate = allocate;
    type->free = free;
    type->shrink = shrink;

    if (!std::strcmp(name, ".data"))
        g_caffDataSectionType = *type;
}

// 0x829FFF08. Ignored while a whole-file load is running.
void Bundle_SetHostCallbacks(uint32_t (*open)(uintptr_t, const char*),
                             uint32_t (*read)(uintptr_t, uint32_t, uint32_t, void*),
                             uint32_t (*expand)(uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t),
                             uint32_t (*close)(uintptr_t),
                             uint32_t (*readAndExpand)(uintptr_t, uint32_t, uint32_t, void*, uint32_t))
{
    if (g_caffLoadsInFlight)
        return;
    g_caffHost.open = open;
    g_caffHost.read = read;
    g_caffHost.expand = expand;
    g_caffHost.close = close;
    g_caffHost.readAndExpand = readAndExpand;
}
