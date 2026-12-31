#pragma once

#include <cstddef>
#include <cstdint>

// Describes one allocation request; AllocInfo_Init fills the fields from the type.
struct AllocInfo
{
    uint32_t type;
    uint32_t physical;
    int32_t physicalAddress;
    uint32_t unk0C;
    uint32_t unk10;
    uint32_t alignment;
    uint32_t protect;
};

void AllocInfo_Init(AllocInfo* info, const uint32_t* type); // 0x82212210

// 0x822056E0. The constructor from a type.
// 0x82233068 is the default one, of type 0.
inline AllocInfo AllocInfo_OfType(uint32_t type = 0)
{
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    return info;
}

// Base vtable 0x82115484: the destructor, then four pure virtual slots.
class IAllocator
{
public:
    virtual ~IAllocator() = default;                                      // 0x823329C0
    virtual void* Alloc(uint32_t size, const AllocInfo& info) = 0;
    virtual void* AllocObject(uint32_t size, const AllocInfo& info) = 0;
    virtual void* Realloc(void* block, uint32_t size) = 0;
    virtual void Free(void* block, const AllocInfo& info) = 0;

    // noexcept so a null Mem_Alloc result skips the constructor, as Game_Init checks.
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);
};

// vtable 0x8200124C; type-1 requests get one static scratch buffer.
class DefaultAllocator : public IAllocator
{
public:
    void* Alloc(uint32_t size, const AllocInfo& info) override;       // 0x82332E70
    void* AllocObject(uint32_t size, const AllocInfo& info) override; // 0x8220D330
    void* Realloc(void* block, uint32_t size) override;               // 0x82332980
    void Free(void* block, const AllocInfo& info) override;           // 0x82223670
};

// vtable 0x820013A4
class HeapAllocator : public IAllocator
{
public:
    void* Alloc(uint32_t size, const AllocInfo& info) override;       // 0x82332E70
    void* AllocObject(uint32_t size, const AllocInfo& info) override; // 0x82332E70
    void* Realloc(void* block, uint32_t size) override;               // 0x82332980
    void Free(void* block, const AllocInfo& info) override;           // 0x8251B4D8
};

// vtable 0x82001210; plain allocations come from heap 1, physical ones from XMem.
class FileAllocator : public IAllocator
{
public:
    void* Alloc(uint32_t size, const AllocInfo& info) override;       // 0x826C96C0
    void* AllocObject(uint32_t size, const AllocInfo& info) override; // 0x8220D2A0
    void* Realloc(void* block, uint32_t size) override;               // 0x826B9BC8
    void Free(void* block, const AllocInfo& info) override;           // 0x82332990

    IAllocator* inner = nullptr;
};

// vtable 0x820012EC: hands every call to g_fileAllocator, or g_defaultAllocator without one.
class AudioAllocator : public IAllocator
{
public:
    AudioAllocator() = default;                                       // 0x826C96A8
    void* Alloc(uint32_t size, const AllocInfo& info) override;       // 0x826C96C0, FileAllocator's
    void* AllocObject(uint32_t size, const AllocInfo& info) override; // 0x821BF8F8
    void* Realloc(void* block, uint32_t size) override;               // 0x826C96E8
    void Free(void* block, const AllocInfo& info) override;           // 0x821D6940
};
extern AudioAllocator g_audioAllocator; // 0x82DB7390, what the R1 audio objects come from

extern IAllocator* g_animAllocator;    // 0x82D9F798
extern IAllocator* g_ioAllocator;      // 0x82D9F7A0
extern IAllocator* g_fileAllocator;    // 0x82DB7394
extern IAllocator* g_defaultAllocator; // 0x82D9A174, a static HeapAllocator at 0x82D9E574

// Inlined wherever an allocator global is used: an unset one falls back to g_defaultAllocator.
inline IAllocator* Allocator_OrDefault(IAllocator* allocator)
{
    return allocator ? allocator : g_defaultAllocator;
}
