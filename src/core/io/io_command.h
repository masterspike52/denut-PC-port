#pragma once

#include <atomic>
#include <cstdint>

#include "core/io/io_alloc.h"

class AsyncCore;
class IoChannel;
class IoDevice;
class IoFile;
struct IoTransfer;

// Win32 error codes the I/O library uses as statuses.
constexpr uint32_t kIoSuccess = 0;
constexpr uint32_t kIoInvalidParameter = 87;   // ERROR_INVALID_PARAMETER
constexpr uint32_t kIoIncomplete = 996;        // ERROR_IO_INCOMPLETE
constexpr uint32_t kIoPending = 997;           // ERROR_IO_PENDING
constexpr uint32_t kIoShutdown = 1115;         // ERROR_SHUTDOWN_IN_PROGRESS
constexpr uint32_t kIoInvalidDevice = 1200;    // ERROR_BAD_DEVICE
constexpr uint32_t kIoNoMemory = 1631;         // returned when a channel can't be allocated
constexpr uint32_t kIoStopPolling = 4321;      // a command asks the channel loop to stop
constexpr uint32_t kIoDeviceBusy = 5010;       // a mount is already pending on the slot

constexpr uint32_t kIoResultComplete = 3;

// 24 bytes; the caller polls status and state from another thread.
struct IoResult
{
    std::atomic<void*> buffer;      // a read's destination, or the Caff a bundle read built
    std::atomic<uint32_t> size;     // bytes read, or a bundle's .data size
    std::atomic<uint32_t> gpuSize;  // a bundle's .gpu size; 0 for plain reads
    std::atomic<uint32_t> status;
    std::atomic<uint32_t> state;
    uint32_t unk14;
};

// Stores the result in *out when given; otherwise *ownedByCommand is set and the command frees it.
IoResult* IoResult_Create(IoResult** out, uint32_t* ownedByCommand, void* buffer); // 0x821B24B0
void IoResult_Delete(IoResult* result);                                    // 0x82294618

using IoCallback = void (*)(IoResult* result, void* userData);

// vtable 0x82167084. Commands are posted to AsyncCore's queue and run on the I/O thread.
class IoCommand : public IoAllocated
{
public:
    IoCommand(IoFile* file, uint32_t deviceIndex, int32_t priority, IoCallback callback, void* userData,
              IoResult* result, uint32_t ownsResult, AsyncCore* core); // 0x822765E0
    virtual ~IoCommand() = default;                                   // 0x826D4598

    virtual uint32_t Execute() = 0;
    virtual uint32_t StartTransfer(IoTransfer** transfer) = 0;
    virtual uint32_t PollTransfer(IoTransfer* transfer) = 0;
    virtual uint32_t FinishTransfer(IoTransfer* transfer) = 0;
    virtual float Cost(const IoTransfer* previous) = 0;
    virtual uint32_t GetLoopStatus() = 0;
    virtual IoChannel* MountedChannel(); // 0x826D3750
    virtual IoDevice* MountedDevice();   // 0x826D38B8

    uint32_t deviceIndex;
    IoFile* file;
    IoCallback callback;
    void* userData;
    IoResult* result;
    uint32_t ownsResult;
    int32_t priority; // -1 until queued, then the channel's lowest level
    AsyncCore* core;
    uint32_t completed;
    uint32_t dequeued; // set once it leaves its priority queue
};

void IoCommand_Complete(IoCommand* command, uint32_t status); // 0x826D3818
void IoCommand_CompleteWithSuccess(IoCommand* command);              // 0x826D3770, completes with status 0
uint32_t AsyncIo_RejectCommand(AsyncCore* core, IoCommand* command, IoResult** callerResult,
                               IoResult* result); // 0x826CDCC8
