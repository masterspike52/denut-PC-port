#pragma once

#include <cstdint>

// Caff is Rare's container: an info stream (sections, names, symbols), a fixup stream, then the sections.
// The format's pointers are 32 bits wide, so the section allocators keep Caff memory below 4 GB.

struct Caff;

using CaffCallback = void (*)(Caff* caff, void* context, uint32_t failed);

// The 32-bit form the format stores pointers in.
inline uint8_t* Caff_Pointer(uint32_t address)
{
    return reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(address));
}

inline uint32_t Caff_Address(const void* pointer)
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pointer));
}

// A pointer field of an asset's record, which is read as a plain T*.
template <typename T>
struct CaffPtr
{
    uint32_t address;
    operator T*() const { return reinterpret_cast<T*>(static_cast<uintptr_t>(address)); }
};

// Caff::flags bits.
constexpr uint32_t kCaffLoaded = 1;
constexpr uint32_t kCaffHeaderRead = 4;
constexpr uint32_t kCaffHeaderChecked = 8;
constexpr uint32_t kCaffOwnsSelf = 0x10;      // freed with the .data allocator
constexpr uint32_t kCaffOwnsStreams = 0x20;
constexpr uint32_t kCaffStreamsRead = 0x40;
constexpr uint32_t kCaffStreamsFinished = 0x80;
constexpr uint32_t kCaffOwnsSections = 0x100;
constexpr uint32_t kCaffSectionsRead = 0x200;
constexpr uint32_t kCaffSectionsFinished = 0x400;
constexpr uint32_t kCaffWholeFileLoaded = 0x800;
constexpr uint32_t kCaffAlignedReads = 0x1000; // the host's readAndExpand reads streams and sections in place
constexpr uint32_t kCaffStreamed = 0x2000;
constexpr uint32_t kCaffFreeDelta = 0x4000;    // Caff_ReleaseDelta frees the delta
constexpr uint32_t kCaffDeltaHeaderChecked = 0x8000;
constexpr uint32_t kCaffDeltaInfoRead = 0x10000;
constexpr uint32_t kCaffDeltaParsed = 0x20000;
constexpr uint32_t kCaffHostEnded = 0x80000000; // port only: the host's close has run for the current file

// Caff::errors bits.
constexpr uint32_t kCaffErrorBadHeader = 1;
constexpr uint32_t kCaffErrorNoCaff = 2;          // only returned, when the Caff couldn't be made
constexpr uint32_t kCaffErrorSectionAlloc = 4;    // a section allocation or shrink failed
constexpr uint32_t kCaffErrorInfoAlloc = 8;       // a stream allocation or the info shrink failed
constexpr uint32_t kCaffErrorOpen = 0x10;
constexpr uint32_t kCaffErrorHeaderRead = 0x20;
constexpr uint32_t kCaffErrorStreamRead = 0x40;
constexpr uint32_t kCaffErrorStreamExpand = 0x80;
constexpr uint32_t kCaffErrorSectionRead = 0x100;
constexpr uint32_t kCaffErrorSectionExpand = 0x200;
constexpr uint32_t kCaffErrorClose = 0x400;
constexpr uint32_t kCaffErrorUnknownSection = 0x800;
constexpr uint32_t kCaffErrorNoAllocator = 0x1000;
constexpr uint32_t kCaffErrorDeltaAlloc = 0x2000;
constexpr uint32_t kCaffErrorBadDelta = 0x4000;
constexpr uint32_t kCaffErrorDeltaInfoRead = 0x8000;
constexpr uint32_t kCaffErrorDeltaExpand = 0x10000;

// CaffHeader::flags bit: the file's data is big-endian.
constexpr uint8_t kCaffBigEndian = 1;

constexpr int kCaffStreamCount = 2;
constexpr int kCaffFixupGroupCount = 2;

// 20 bytes, in the header.
struct CaffStreamInfo
{
    uint32_t fileSize; // bytes in the file
    uint32_t data;     // allocated by AllocateStreams
    uint32_t offset;
    uint32_t paddedSize;
    uint32_t size;
};

// The first 120 bytes of the file.
struct CaffHeader
{
    char magic[4];       // "CAFF"
    char version[16];    // "07.08.06.0036"
    uint32_t headerSize; // 0x14
    uint32_t checksum;        // Caff_Checksum of the header with this field zeroed
    uint32_t symbolNameCount; // 0x1C, entries in Caff::symbolNameOffsets
    uint32_t symbolCount;
    uint32_t swapCount0;
    uint32_t swapOffsetCount0;
    uint32_t relocCount0;
    uint32_t relocOffsetCount0;
    uint32_t swapCount1;
    uint32_t swapOffsetCount1;
    uint32_t relocCount1;
    uint32_t relocOffsetCount1;
    uint32_t unk44;
    uint8_t flags;
    uint8_t sectionCount;
    uint8_t compressed; // 0x4A, nonzero: streams and sections smaller than fileSize also go through g_caffHost.expand
    uint8_t pad4B;
    uint32_t namesSize; // bytes of section names after the section records
    CaffStreamInfo streams[kCaffStreamCount]; // 0 is the info stream, 1 the fixups
};
static_assert(sizeof(CaffHeader) == 120);

#pragma pack(push, 1)
// 33 bytes, in the info stream.
struct CaffSection
{
    uint32_t nameOffset;
    uint8_t alignmentLog2;
    uint32_t symbol; // 1-based symbol of the section itself, or 0
    uint32_t fileSize;
    uint32_t data;
    uint32_t dataPadding; // from data to the first aligned byte
    uint32_t offset;
    uint32_t paddedSize;
    uint32_t size;
};
static_assert(sizeof(CaffSection) == 33);

// 14 bytes, in the info stream.
struct CaffSymbol
{
    uint32_t id;
    uint32_t address; // an offset into its section until ApplyFixups makes it absolute
    uint32_t size;
    uint8_t section; // 1-based
    uint8_t unk0D;
};
static_assert(sizeof(CaffSymbol) == 14);

// The first 59 bytes of a delta ("CAFD") file; its info follows.
struct CaffDeltaHeader
{
    char magic[4];         // "CAFD"
    char version[16];      // "26.10.06.0037"
    char baseVersion[16];  // the version the patched Caff must have
    uint32_t infoFullSize; // the info's size once the host has expanded it
    uint32_t infoSize;     // the info's size in the file
    uint32_t recordCount;
    uint32_t unk30;
    uint32_t patchSize;    // bytes of patch data before the section names
    uint8_t sectionCount;  // entries in the section map: one per section of the patched Caff
    uint8_t bigEndian;     // 1 when the info is big-endian
    uint8_t compressed;
};
static_assert(sizeof(CaffDeltaHeader) == 59);

// CaffDeltaRecord::type.
constexpr uint8_t kCaffDeltaKeep = 0;
constexpr uint8_t kCaffDeltaNew = 1;    // the patch data is the new contents
constexpr uint8_t kCaffDeltaPatch = 2;  // Group82BC7E58 builds the new contents from the old
constexpr uint8_t kCaffDeltaRemove = 3;

// 28 bytes, in a delta's info. Record 0 is the header, 1 and 2 the streams, then one per new section.
struct CaffDeltaRecord
{
    uint8_t type;
    uint8_t pad01[3];
    uint32_t name;     // the section type's name, among the delta's names
    uint32_t baseSize; // bytes of the old contents
    uint32_t size;     // bytes of the new contents
    uint32_t dataSize; // bytes of patch data
    uint32_t offset;   // the old contents are read this far into the block, for the patch to build in place
    uint32_t data;     // the patch data
};
static_assert(sizeof(CaffDeltaRecord) == 28);
#pragma pack(pop)

// 20 bytes, in the fixup stream: swap elementCount fields of elementSize at each of count offsets.
struct CaffSwapRecord
{
    uint32_t symbol;
    uint32_t count;
    uint32_t elementCount;
    uint32_t elementSize;
    uint32_t stride;
};

// 12 bytes, in the fixup stream: count offsets in fromSymbol hold offsets into toSymbol.
struct CaffRelocRecord
{
    uint32_t fromSymbol;
    uint32_t toSymbol;
    uint32_t count;
};

// The fixup stream's tables for one group.
struct CaffFixups
{
    CaffSwapRecord* swaps;
    uint32_t* swapOffsets;
};

// The Xbox object is 392 bytes followed by the header, read to the Caff's alignment.
// A delta Caff is the same object: deltaHeader replaces header, and the delta fields unk28 to symbolNameOffsets.
struct Caff
{
    char* name;
    uint32_t alignment;
    uint32_t readOffset; // 0x08
    uint32_t errors;
    uint32_t flags;
    CaffCallback callback;
    void* allocContext;
    union
    {
        CaffHeader* header;
        CaffDeltaHeader* deltaHeader;
    };
    Caff* deltaBase;     // the delta patching this Caff; a delta's is the Caff it patches
    uint32_t hostSource; // 0x24, the host source when set; never set, as its hook (0x82DA8BE4) is never written
    uint32_t unk28; // bytes at unk2C
    uint8_t* unk2C;
    CaffSection* sections;
    char* names;
    uint32_t symbolNamesSize;    // 0x38, bytes at symbolNames
    uint32_t* symbolNameOffsets; // 0x3C
    uint8_t* symbolNames;        // 0x40
    CaffSymbol* symbols;
    CaffFixups swaps[kCaffFixupGroupCount];
    CaffRelocRecord* relocs0;
    uint32_t* relocOffsets0;
    CaffRelocRecord* relocs1;
    uint32_t* relocOffsets1;
    uint32_t pendingSections; // 0x68, section reads a whole-file load still waits for
    uint32_t pendingStreams;  // 0x6C, stream reads a whole-file load still waits for
    uint32_t symbolCount;
    uint32_t sectionSymbolId; // symbol lookups skip this id
    uint8_t dataSection;      // 1-based index of .data
    uint8_t streamIndex;      // the last stream AllocateStreams placed
    uint8_t swapped[kCaffFixupGroupCount];
    uint8_t relocated[kCaffFixupGroupCount];
    uint8_t pad7E[2];

    // A delta's tables, from CaffDelta_ParseInfo.
    uint8_t* deltaSectionMap;       // per old section: its 1-based new section, or 0 when dropped
    uint8_t* deltaAddresses;        // unaligned 32-bit: the header, the streams, then each old section's data
    CaffDeltaRecord* deltaRecords;
    uint8_t* deltaNames;
    uint8_t* deltaPatches;
    uint32_t deltaInHand;           // info bytes the header read already brought

    char nameBuffer[260];
    alignas(4) uint8_t headerStorage[sizeof(CaffHeader)]; // more past the end when the alignment pads the read
};

// 24 bytes on the Xbox. How sections of one name are allocated; ".data" also allocates the Caff itself.
struct CaffSectionType
{
    char name[12];
    void* (*allocate)(void* context, uint32_t size, uint32_t alignment);
    void (*free)(void* context, void* block);
    void* (*shrink)(void* context, void* block, uint32_t size);
};

constexpr int kCaffSectionTypeCount = 8;

extern CaffSectionType g_caffSectionTypes[kCaffSectionTypeCount]; // 0x82DA8AF0
extern CaffSectionType g_caffDataSectionType;                     // 0x82DA8BB0, a copy of ".data"
extern uint8_t g_caffSectionTypeCount;                            // 0x82DA8BC8

// 40 bytes on the Xbox. Builds a Caff from a file fed in pieces.
struct CaffStream
{
    uint32_t status; // kCaffStream*
    uint32_t error;
    uint32_t stage;
    Caff* caff;
    uint32_t received; // bytes into the current target
    CaffCallback callback;
    void* allocContext;
    CaffSection* section;
    CaffStreamInfo* stream;
    uint32_t remaining; // bytes still due for the current target
};

constexpr uint32_t kCaffStreamIdle = 0; // waiting for data
constexpr uint32_t kCaffStreamRunning = 1;
constexpr uint32_t kCaffStreamDone = 2;
constexpr uint32_t kCaffStreamFailed = 3;
constexpr uint32_t kCaffStreamCancelled = 4;

void CaffStream_Init(CaffStream* stream, CaffCallback callback, void* allocContext); // 0x82C4F670
uint32_t CaffStream_Size();                                                         // 0x82C4F668
void CaffStream_GetCaff(const CaffStream* stream, Caff** caff);                     // 0x82C4F6A8
uint32_t CaffStream_GetStatus(const CaffStream* stream);                            // 0x82C4F6B8
uint32_t CaffStream_NextStream(CaffStream* stream);                                 // 0x82C4F6C0
uint32_t CaffStream_NextSection(CaffStream* stream);                                // 0x82C4F730
void CaffStream_Feed_helper(CaffStream* stream, const uint8_t** data, uint32_t* size); // 0x82C4F7A0
uint32_t CaffStream_Feed(CaffStream* stream, const void* data, uint32_t size);      // 0x82C4F850

void Caff_Swap(void* value, uint32_t size);              // 0x82A027D8
uint32_t Caff_Checksum(const void* data, uint32_t size); // 0x82A03BD8
bool Caff_NeedsSwap(const Caff* caff);                   // 0x829FFB88
bool Caff_IsLoaded(const Caff* caff);                    // 0x82A00FC0
void* Caff_AllocateZeroed(void* context, uint32_t size); // 0x829FF478
uint32_t Caff_CreateForStream(const char* name, CaffCallback callback, void* allocContext, Caff** out,
                              uint32_t flags, uint32_t alignment); // 0x829FF4F0
uint32_t Caff_CheckHeader(Caff* caff);                   // 0x82A02588
void Caff_SwapHeader(Caff* caff);                        // 0x829FFBA0
uint32_t Caff_AllocateStreams(Caff* caff);               // 0x829FFDC0
void Caff_ParseInfo(Caff* caff, bool full, bool swapped); // 0x82A01D30
uint32_t Caff_AllocateSections(Caff* caff, bool streamed); // 0x829FF5B0
void Caff_ShrinkInfo(Caff* caff);                        // 0x829FF9F0
void Caff_ShrinkSections(Caff* caff);                    // 0x829FFAD0
void Caff_SwapData(Caff* caff, const CaffSwapRecord* swaps, uint32_t swapCount, const uint32_t* swapOffsets,
                   const CaffRelocRecord* relocs, uint32_t relocCount, const uint32_t* relocOffsets); // 0x82A023B0
void Caff_RelocatePointers(Caff* caff, const CaffRelocRecord* relocs, uint32_t relocCount,
                           const uint32_t* offsets);     // 0x82A024C8
void Caff_ApplyFixups(Caff* caff);                       // 0x82A026B0
void Caff_FreeFixups(Caff* caff);                        // 0x829FFA70
void Caff_CountSymbols(Caff* caff);                      // 0x829FF298
uint32_t Caff_SymbolBase(const Caff* caff, uint32_t symbol); // 0x82A00F90
uint8_t Caff_FindSection(const Caff* caff, const char* name); // 0x82A00F00, 1-based; 0 if missing
uint32_t Caff_SectionSize(const Caff* caff, const char* name); // 0x829FF2D8
void Caff_FindSymbolRecord(const Caff* caff, uint32_t id, CaffSymbol** out); // 0x829FF110
void Caff_SymbolAddress(const Caff* caff, uint32_t id, void** out);         // 0x829FF1A8

// What Caff_SymbolInfo fills in; all zero when the symbol isn't in .data.
struct CaffSymbolInfo
{
    void* address;
    uint32_t size;
    const char* name; // null when the Caff kept no symbol names
};

uint32_t Caff_SymbolCount(const Caff* caff);                              // 0x829FF0B0
void Caff_SymbolInfo(const Caff* caff, uint32_t id, CaffSymbolInfo* out); // 0x829FF1F8
bool Caff_HasCaffMagic(const void* data);                                 // 0x82A00EB0
void Caff_util_829FF4D8(void* context, void* block);     // 0x829FF4D8
void Caff_ReleaseDelta(Caff* caff);                      // 0x82A010C0
void Caff_Free(Caff* caff);                              // 0x829FFCA8

// The whole-file load: each step reads through g_caffHost and hands the status to the next.
// The Xbox steps also take an async loader whose table (0x821989A0) is never referenced; the port drops it.
uint32_t Caff_Load(const char* name, CaffCallback callback, void* allocContext, Caff** out,
                   uint32_t alignment); // 0x82A00E50
uint32_t Caff_LoadBegin(const char* name, CaffCallback callback, void* allocContext, Caff** out, uint32_t flags,
                        uint32_t alignment, bool reuse); // 0x82A00CF0
uint32_t Group829FFF50(Caff* caff, CaffCallback callback); // 0x829FFF50, frees a failed load
uint32_t Caff_LoadReadHeader(Caff* caff, uint32_t status);     // 0x82A00C18
uint32_t Caff_LoadOnHeaderRead(Caff* caff, uint32_t status);   // 0x82A00B30
uint32_t Caff_LoadReadStreams(Caff* caff);                     // 0x82A008D8
uint32_t Caff_LoadOnStreamsRead(Caff* caff, uint32_t status);  // 0x82A006C8
void UsesStr_CAFF_helper_829FF758(Caff* caff);                 // 0x829FF758
uint32_t Caff_LoadReadSections(Caff* caff, uint32_t status);   // 0x82A00420
uint32_t Caff_LoadOnSectionsRead(Caff* caff, uint32_t status); // 0x82A001D8
void UsesStr_CAFF_helper_829FF888(Caff* caff);                 // 0x829FF888
uint32_t Caff_LoadFinish(Caff* caff, uint32_t status);         // 0x82A00048

// Delta ("CAFD") files: the delta's info loads into a delta Caff, then the Caff it patches loads and is patched.
// No load in this game meets one, as BundleDatabase_LoadFromMemory only gets "CAFF" files.
uint32_t Caff_LoadOnDeltaHeader(Caff* caff);                                       // 0x82A01A90
uint32_t Caff_CreateForDelta(Caff* caff, uint32_t size, Caff* base, Caff** out);   // 0x82A00FD0
uint32_t Caff_LoadOnDeltaInfoRead(Caff* delta, uint32_t status);                   // 0x82A01990
uint32_t Caff_LoadDeltaBase(Caff* delta, uint32_t status);                         // 0x82A01850
void CaffDelta_ParseInfo(Caff* delta);                                             // 0x82A01740
void Caff_shared(const Caff* delta, uint32_t index, uint32_t* out);                // 0x82A01118
void Caff_util_82A01180(const Caff* delta, uint32_t index, uint32_t* out);         // 0x82A01180
uint32_t CaffDelta_Apply(Caff* caff);                                              // 0x82A014C0
uint32_t CaffDelta_ApplyToStreams(Caff* caff);                                     // 0x82A011B8
uint32_t CaffDelta_ApplyToSections(Caff* caff);                                    // 0x82A01340
int32_t Group82BC7E58_82BC7F40(const uint8_t* bytes);                              // 0x82BC7F40
void Group82BC7E58(const uint8_t* source, uint32_t sourceSize, uint8_t* dest, uint32_t destSize, uint8_t* patch,
                   uint32_t patchSize); // 0x82BC7E58

// 0x82DA8BCC. What the whole-file loads (Caff_Load) read through; the streamed loads don't use it.
// Each callback returns a status, 0 for success; the source is Caff::hostSource, or else the allocation context.
struct CaffHost
{
    uint32_t (*open)(uintptr_t source, const char* name);
    uint32_t (*read)(uintptr_t source, uint32_t offset, uint32_t size, void* dest);
    uint32_t (*readAndExpand)(uintptr_t source, uint32_t offset, uint32_t size, void* dest, uint32_t fileSize); // 0x08
    // Turns size bytes read at from into fileSize bytes at to, which the reads left room for.
    uint32_t (*expand)(uintptr_t source, uint32_t from, uint32_t size, uint32_t to, uint32_t fileSize); // 0x0C
    uint32_t (*close)(uintptr_t source); // 0x10, nonzero adds kCaffErrorClose when a load ends
};

extern CaffHost g_caffHost;
extern int32_t g_caffLoadsInFlight; // whole-file loads in flight; the host can't change meanwhile

void Bundle_SetHostCallbacks(uint32_t (*open)(uintptr_t, const char*),
                             uint32_t (*read)(uintptr_t, uint32_t, uint32_t, void*),
                             uint32_t (*expand)(uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t),
                             uint32_t (*close)(uintptr_t),
                             uint32_t (*readAndExpand)(uintptr_t, uint32_t, uint32_t, void*, uint32_t)); // 0x829FFF08

void Bundle_FindSectionType(const char* name, CaffSectionType** out); // 0x829FF328
void Bundle_RegisterSectionType(const char* name, void* (*allocate)(void*, uint32_t, uint32_t),
                                void (*free)(void*, void*), void* (*shrink)(void*, void*, uint32_t)); // 0x829FF3B0
