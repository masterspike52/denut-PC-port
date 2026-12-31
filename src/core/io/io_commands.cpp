#include "core/io/io_commands.h"

#include <algorithm>
#include <cstring>

#include "core/io/async_core.h"
#include "core/io/bundle_reader.h"
#include "core/io/io_channel.h"
#include "core/io/io_device.h"

namespace
{
constexpr uint32_t kInvalidHandle = 6; // ERROR_INVALID_HANDLE

uint32_t MapStartStatus(uint32_t status)
{
    return status == kIoPending || status == kIoIncomplete ? kIoSuccess : status;
}

// 0x826D4878, shared by the open and close commands.
float FixedCost(IoCommand* command)
{
    return command->MountedChannel()->fixedCost;
}
} // namespace

// 0x826D4620
uint32_t CreateChannelCommand::Execute()
{
    return AsyncCore_CreateChannel(core, id, levelCount, maxTransferSize, sectorSize, fixedCost, byteCost,
                                   costBudget, bufferCount);
}

uint32_t CreateChannelCommand::StartTransfer(IoTransfer**)
{
    return 0;
}

uint32_t CreateChannelCommand::PollTransfer(IoTransfer*)
{
    return 0;
}

uint32_t CreateChannelCommand::FinishTransfer(IoTransfer*)
{
    return 0;
}

float CreateChannelCommand::Cost(const IoTransfer*)
{
    return 0.0f;
}

uint32_t CreateChannelCommand::GetLoopStatus()
{
    return 0;
}

// 0x826D4540
uint32_t MountDeviceCommand::Execute()
{
    IoDeviceSlot& slot = core->devices[deviceIndex];
    if (slot.mounted)
        return kIoDeviceBusy;
    slot.mounted = 1;
    return AsyncCore_MountDevice(core, device, name, deviceIndex, channelId, result);
}

uint32_t MountDeviceCommand::StartTransfer(IoTransfer**)
{
    return 0;
}

uint32_t MountDeviceCommand::PollTransfer(IoTransfer*)
{
    return 0;
}

uint32_t MountDeviceCommand::FinishTransfer(IoTransfer*)
{
    return 0;
}

float MountDeviceCommand::Cost(const IoTransfer*)
{
    return 0.0f;
}

uint32_t MountDeviceCommand::GetLoopStatus()
{
    return 0;
}

// 0x826D4668
uint32_t OpenFileCommand::Execute()
{
    if (!core->devices[deviceIndex].mounted)
        return kIoInvalidDevice;

    file->flags.fetch_or(kIoFileOpening);

    // Runs before ProcessCommands picks a level, so an unset priority (-1) has no queue to look at.
    if (priority >= 0)
    {
        IoPriorityQueue& queue = MountedChannel()->levels[priority];
        if (!queue.commands.empty())
        {
            IoCommand* front = queue.commands.front();
            if (front)
                file->OnOpenQueued(front->file);
        }
    }
    return kIoIncomplete;
}

// 0x826D4768
uint32_t OpenFileCommand::StartTransfer(IoTransfer** transfer)
{
    IoDevice_AllocTransfer(MountedDevice(), transfer);
    (*transfer)->command = this;
    (*transfer)->file = file;
    (*transfer)->result = result;

    IoDevice* device = core->devices[deviceIndex].device;
    uint32_t status;
    if (mode == 0)
        status = device->OpenRead(*transfer);
    else if (mode == 1)
        status = device->OpenWrite(*transfer);
    else
        return kIoInvalidParameter;
    return MapStartStatus(status);
}

// 0x826D4850
uint32_t OpenFileCommand::PollTransfer(IoTransfer* transfer)
{
    return core->devices[deviceIndex].device->PollOpen(transfer);
}

// 0x826D48A8
uint32_t OpenFileCommand::FinishTransfer(IoTransfer* transfer)
{
    if (transfer->status)
        file->flags.store(kIoFileFailed);
    else
        file->flags.store((file->flags & ~(kIoFileOpening | kIoFileOpen)) | kIoFileOpen);
    return transfer->status;
}

float OpenFileCommand::Cost(const IoTransfer*)
{
    return FixedCost(this);
}

uint32_t OpenFileCommand::GetLoopStatus()
{
    return 0;
}

// 0x826D4908
ReadFileCommand::~ReadFileCommand()
{
    if (state)
    {
        Owner()->Release(state);
        state = nullptr;
    }
}

BundleReader* ReadFileCommand::Owner() const
{
    return owner == -1 ? nullptr : core->bufferOwners[owner];
}

// Inlined into FinishTransfer twice: gives back result->buffer to whoever made it.
void ReadFileCommand::FreeResultBuffer()
{
    void* buffer = result->buffer;
    if (!buffer)
        return;
    if (ownsBuffer == 1)
        IoFree(buffer);
    else if (!callerBuffer)
        Owner()->FreeBuffer(buffer);
    result->buffer.store(nullptr, std::memory_order_release);
}

// 0x826D49F0
uint32_t ReadFileCommand::Execute()
{
    if (!core->devices[deviceIndex].mounted)
        return kIoInvalidDevice;
    const uint32_t flags = file->flags;
    if (!(flags & kIoFileOpen) && !(flags & kIoFileOpening))
        return kInvalidHandle;
    ++file->pendingReads;
    return kIoIncomplete;
}

// 0x826D4A48
uint32_t ReadFileCommand::StartTransfer(IoTransfer** transfer)
{
    if (!bytesStarted)
    {
        const int32_t sectorSize = static_cast<int32_t>(MountedChannel()->sectorSize);
        const uint32_t flags = file->flags;
        if (flags & kIoFileOpening)
            return kIoIncomplete;
        if (!(flags & kIoFileOpen))
        {
            result->status.store(kInvalidHandle, std::memory_order_release);
            --file->pendingReads;
            return kInvalidHandle;
        }

        if (!size)
            MountedDevice()->GetSize(file, &size);
        alignedOffset = static_cast<int32_t>(offset) / sectorSize * sectorSize;
        alignedSize = size - alignedOffset + offset;

        if (!result->buffer && !Owner())
        {
            const uint32_t sector = MountedDevice()->channel->sectorSize;
            result->buffer.store(IoAlloc((alignedSize + sector - 1) & ~(sector - 1)), std::memory_order_release);
            ownsBuffer = 1;
        }
        result->status.store(kIoPending, std::memory_order_release);
    }

    const uint32_t chunk = std::min(alignedSize - bytesStarted, MountedChannel()->maxTransferSize);
    uint8_t* buffer = IoChannel_AcquireBuffer(MountedChannel());
    if (!buffer)
        return kIoIncomplete;

    IoDevice_AllocTransfer(MountedDevice(), transfer);
    (*transfer)->command = this;
    (*transfer)->size = chunk;
    (*transfer)->file = file;
    (*transfer)->result = result;
    (*transfer)->offset = alignedOffset + bytesStarted;
    (*transfer)->buffer = buffer;

    const uint32_t status = core->devices[deviceIndex].device->Read(*transfer);
    bytesStarted += chunk;
    if (status == kIoPending || status == kIoIncomplete || status == kIoSuccess)
        return bytesStarted < alignedSize ? kIoPending : kIoSuccess;
    return status;
}

// 0x826D4D38. Chunks are consumed strictly in file order; a later chunk waits for the ones before it.
uint32_t ReadFileCommand::PollTransfer(IoTransfer* transfer)
{
    const uint32_t resultStatus = result->status;
    if (resultStatus != kIoPending && resultStatus != kIoIncomplete)
    {
        bytesDone += transfer->size;
        return result->status;
    }

    const uint32_t status = core->devices[deviceIndex].device->GetReadResult(transfer);
    if (status == kIoPending || status == kIoIncomplete)
        return status;
    if (status)
    {
        bytesDone += transfer->size;
        return status;
    }

    if (bytesDone != transfer->offset - alignedOffset)
        return kIoPending;

    // The first chunk starts at the sector boundary, so skip the bytes before offset.
    const uint32_t head = alignedSize - size;
    auto* data = static_cast<const uint8_t*>(transfer->buffer);
    uint32_t length = transfer->size;

    BundleReader* reader = Owner();
    if (!reader)
    {
        uint32_t destOffset = alignedOffset - offset + bytesDone;
        if (!bytesDone)
        {
            destOffset = 0;
            data += head;
            length -= head;
        }
        std::memcpy(static_cast<uint8_t*>(result->buffer.load()) + destOffset, data, length);
        IoChannel_ReleaseBuffer(MountedChannel(), transfer->buffer);
        transfer->buffer = nullptr;
        bytesDone += transfer->size;
        return kIoSuccess;
    }

    if (!bytesDone)
    {
        state = reader->Begin(userData, data, length);
        Owner()->OnReadStarted(state, file, size, userData, result);
        data += head;
        length -= head;
    }
    Owner()->Feed(state, data, length, transfer->file, transfer->result);
    IoChannel_ReleaseBuffer(MountedChannel(), transfer->buffer);
    transfer->buffer = nullptr;
    bytesDone += transfer->size;
    if (bytesDone < alignedSize)
        return kIoSuccess;

    const uint32_t finishStatus = Owner()->Finish(state, transfer->file, transfer->result);
    Owner()->Release(state);
    state = nullptr;
    return finishStatus;
}

// 0x826D50E0
uint32_t ReadFileCommand::FinishTransfer(IoTransfer* transfer)
{
    if (!transfer->status)
    {
        if (bytesDone < alignedSize)
            return kIoPending;

        if (outBuffer)
            *outBuffer = result->buffer;
        if (!Owner())
        {
            result->size.store(size, std::memory_order_release);
            result->gpuSize.store(0, std::memory_order_release);
        }
        if (outSize)
            *outSize = result->gpuSize + result->size;
        --file->pendingReads;

        const uint32_t status = result->status;
        if (status == kIoPending || status == kIoIncomplete)
            return kIoSuccess;
        FreeResultBuffer();
        return result->status;
    }

    // A failed chunk: count the chunks that never started as done, so the last one in flight finishes.
    result->status.store(transfer->status, std::memory_order_release);
    const uint32_t notStarted = alignedSize - bytesStarted;
    bytesDone += notStarted;
    if (bytesDone < alignedSize)
        return kIoPending;

    if (notStarted && !dequeued)
    {
        dequeued = 1;
        IoPriorityQueue_PopFront(&MountedChannel()->levels[priority]);
    }
    --file->pendingReads;
    FreeResultBuffer();
    return transfer->status;
}

// 0x826D5088
float ReadFileCommand::Cost(const IoTransfer*)
{
    return static_cast<float>(static_cast<int32_t>(size)) * MountedChannel()->byteCost;
}

uint32_t ReadFileCommand::GetLoopStatus()
{
    return 0;
}

// 0x826D53D0
uint32_t CloseFileCommand::Execute()
{
    const uint32_t flags = file->flags;
    if (!core->devices[deviceIndex].mounted)
        return kIoInvalidDevice;
    if (!(flags & kIoFileOpen) && !(flags & kIoFileOpening))
        return kInvalidHandle;
    file->flags.store(flags | kIoFileClosing);
    return kIoIncomplete;
}

// 0x826D5440
uint32_t CloseFileCommand::StartTransfer(IoTransfer** transfer)
{
    const uint32_t flags = file->flags;
    if ((flags & kIoFileOpening) || file->pendingReads > 0)
        return kIoIncomplete;

    if (!(flags & kIoFileOpen))
    {
        result->status.store(kInvalidHandle, std::memory_order_release);
        return kInvalidHandle;
    }

    IoDevice_AllocTransfer(MountedDevice(), transfer);
    (*transfer)->command = this;
    result->status.store(kIoPending, std::memory_order_release);
    (*transfer)->file = file;
    (*transfer)->result = result;
    return MapStartStatus(core->devices[deviceIndex].device->Close(*transfer));
}

// 0x826D5540
uint32_t CloseFileCommand::PollTransfer(IoTransfer* transfer)
{
    return core->devices[deviceIndex].device->PollClose(transfer);
}

// 0x826D5568
uint32_t CloseFileCommand::FinishTransfer(IoTransfer* transfer)
{
    if (transfer->status)
        file->flags.store(kIoFileFailed);
    else
        file->flags.store((file->flags & ~(kIoFileClosing | kIoFileClosed)) | kIoFileClosed);
    return transfer->status;
}

float CloseFileCommand::Cost(const IoTransfer*)
{
    return FixedCost(this);
}

uint32_t CloseFileCommand::GetLoopStatus()
{
    return 0;
}
