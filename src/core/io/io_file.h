#pragma once

#include <atomic>
#include <cstdint>

#include "core/asset_id.h"
#include "core/io/io_alloc.h"

constexpr int kIoPathSize = 260;

// IoFile flag bits.
constexpr uint32_t kIoFileOpening = 1;
constexpr uint32_t kIoFileOpen = 2;
constexpr uint32_t kIoFileClosing = 4;
constexpr uint32_t kIoFileClosed = 8;
constexpr uint32_t kIoFileFailed = 0x100;

uint32_t AsyncIo_HashFileName(const char* name); // 0x82A03B60

// Describes a file to open; IoFile copies it. Base vtable 0x82166EC0, the plain one 0x8210F1A4.
class IoFileDesc
{
public:
    virtual ~IoFileDesc() = default; // 0x826CEFE8
    virtual uint32_t Hash() const    // 0x826CCE48
    {
        return AsyncIo_HashFileName(path);
    }

    uint32_t deviceIndex = 0;
    int32_t bufferOwner = 0; // AsyncCore::bufferOwners slot its reads go through
    const char* path = nullptr;
    const char* path2 = nullptr;
    uint32_t baseOffset = 0;
    uint32_t sortKey = 0;
    uint32_t revision = 0; // from the database index; a newer revision replaces an older file
};

// 572 bytes. Base vtable 0x82166F2C, this class's 0x8210F038.
class IoFile : public IoAllocated
{
public:
    explicit IoFile(const IoFileDesc& desc); // 0x826CF030
    virtual ~IoFile() = default;             // 0x82293FD0
    virtual int32_t Compare(const IoFile* other) const; // 0x826CF180
    virtual void OnOpenQueued(IoFile* other);                    // 0x824E3AD0, does nothing
    virtual bool Matches(const IoFileDesc& desc) const; // 0x826CF130
    virtual uint32_t Hash() const;                      // 0x826CF1A8

    std::atomic<uint32_t> size = 0;  // filled in once the open finishes
    std::atomic<uint32_t> flags = 0; // kIoFile* bits
    uint32_t unk0C = 0;
    uint32_t deviceIndex;
    std::atomic<int32_t> openCount = 0; // AsyncCore_OpenFile/CloseFile references
    std::atomic<int32_t> pendingReads = 0; // a close waits while this is above 0
    int32_t bufferOwner;
    std::atomic<int32_t> pendingCommands = 0; // AsyncCore_Cleanup frees a retired file at 0
    char path[kIoPathSize];
    char path2[kIoPathSize];
    uint32_t baseOffset; // added to every read offset
    uint32_t sortKey;    // the channel queues order commands by it
    uint32_t revision;
    std::atomic<void*> handle = nullptr; // set by the device's open
};

// IoFile's vtable, allocated larger: what the bundle, stream bundle and DLC databases resolve keys to.
// 580 bytes on the Xbox (576 for DLC, which has no assetId).
class EntryFile : public IoFile
{
public:
    using IoFile::IoFile;

    uint32_t entry = 0;  // 0x23C: the bundle symbol, the stream entry's size, or the DLC asset's id
    AssetId assetId = 0; // 0x240, bundle and stream bundle files only
};

// vtable 0x82166F6C; AsyncCore creates and destroys every IoFile through it.
class IoFileFactory : public IoAllocated
{
public:
    virtual ~IoFileFactory() = default;                           // 0x826CF538
    virtual IoFile* Create(const IoFileDesc& desc, uintptr_t unk); // 0x826CF580
    virtual void Destroy(IoFile* file);                           // 0x82297AD0
};
