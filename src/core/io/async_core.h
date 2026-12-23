#pragma once

#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "core/io/io_alloc.h"
#include "core/io/io_command.h"

class BundleReader;
class IoChannel;
class IoDevice;
class IoFile;
class IoFileDesc;
class IoFileFactory;
class IoQueue;

constexpr int kIoDeviceSlotCount = 64;
constexpr int kIoBufferOwnerCount = 64;

// 40 bytes on the Xbox.
struct IoDeviceSlot
{
    char name[32];
    IoDevice* device;
    uint32_t mounted; // set when a mount command runs, before the device is attached
};

// 3004 bytes. The I/O thread drains its command queue and drives every channel's transfers.
class AsyncCore : public IoAllocated
{
public:
    explicit AsyncCore(IoQueue* queuePrototype); // 0x826CCE50

    IoQueue* commands;
    std::vector<IoChannel*> channels;
    std::vector<IoChannel*> secondaryChannels; // polled after channels; a 4321 status stops its loop
    IoDeviceSlot devices[kIoDeviceSlotCount];
    BundleReader* bufferOwners[kIoBufferOwnerCount]; // give back read buffers they handed out
    void (*errorHook)(IoResult* result);
    IoFileFactory* fileFactory;
    std::unordered_multimap<uint32_t, IoFile*> openFiles; // keyed by path hash
    std::vector<IoFile*> retiredFiles; // closed files waiting for their last command
    std::recursive_mutex lock;
};

extern AsyncCore* g_asyncCore;           // 0x82DF0B14
extern IoFileFactory* g_ioFileFactory;   // 0x82DF0B18

uint32_t AsyncCore_ProcessCommands(AsyncCore* core); // 0x826CD048
uint32_t AsyncCore_PollTransfers(AsyncCore* core);   // 0x826CD168
uint32_t AsyncCore_StartTransfers(AsyncCore* core);  // 0x826CD310
void AsyncCore_Cleanup(AsyncCore* core);             // 0x826CE098

uint32_t AsyncCore_PostMountDevice(IoDevice* prototype); // 0x826CD4B0
uint32_t AsyncCore_PostCreateChannel();                  // 0x826CD610
uint32_t AsyncCore_PostOpen(AsyncCore* core, IoFile* file, int32_t priority, IoCallback callback, void* userData,
                            IoResult** out); // 0x826CD760
uint32_t AsyncCore_PostClose(AsyncCore* core, IoFile* file, int32_t priority, IoCallback callback, void* userData,
                             IoResult** out); // 0x826CD878
// A null buffer has the command allocate one, unless an owner consumes the data instead.
uint32_t AsyncCore_PostRead(AsyncCore* core, IoFile* file, int32_t owner, uint32_t offset, uint32_t size,
                            void* buffer, void** outBuffer, uint32_t* outSize, int32_t priority,
                            IoCallback callback, void* userData, IoResult** out); // 0x821B2620
void AsyncCore_ReleaseBuffer(AsyncCore* core, void* buffer, int32_t owner); // 0x826CD988

uint32_t AsyncCore_MountDevice(AsyncCore* core, IoDevice* device, const char* name, uint32_t deviceIndex,
                               uint8_t channelId, IoResult* result); // 0x826CDA20
uint32_t AsyncCore_CreateChannel(AsyncCore* core, uint8_t id, uint8_t levelCount, uint32_t maxTransferSize,
                                 uint32_t sectorSize, float fixedCost, float byteCost, float costBudget,
                                 uint8_t bufferCount); // 0x826CDB68
// openContext reaches the file factory, which ignores it; callers pass open flags or a pointer.
IoFile* AsyncCore_OpenFile(AsyncCore* core, const IoFileDesc& desc, uintptr_t openContext); // 0x826CDD40
void AsyncCore_CloseFile(AsyncCore* core, IoFile* file);                           // 0x826CDEF8
