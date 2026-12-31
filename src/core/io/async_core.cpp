#include "core/io/async_core.h"

#include <cstring>

#include "core/io/bundle_reader.h"
#include "core/io/io_channel.h"
#include "core/io/io_commands.h"
#include "core/io/io_device.h"
#include "core/io/io_file.h"
#include "core/io/io_queue.h"
#include "core/string_util.h"

AsyncCore* g_asyncCore;
IoFileFactory* g_ioFileFactory;

namespace
{
constexpr size_t kOpenFileBuckets = 8;
constexpr float kOpenFileMaxLoad = 4.0f;
} // namespace

// 0x826CCE50. The Xbox build also brackets one allocation with clock slot-11 calls, which do nothing.
AsyncCore::AsyncCore(IoQueue* queuePrototype)
    : commands(queuePrototype->Clone()), devices{}, bufferOwners{}, errorHook(nullptr),
      fileFactory(g_ioFileFactory)
{
    openFiles.max_load_factor(kOpenFileMaxLoad);
    openFiles.rehash(kOpenFileBuckets);
}

// 0x826CD048
uint32_t AsyncCore_ProcessCommands(AsyncCore* core)
{
    uint32_t count = 0;
    for (;;)
    {
        void* item = nullptr;
        core->commands->Pop(&item);
        auto* command = static_cast<IoCommand*>(item);
        if (!command)
            break;
        ++count;

        const uint32_t status = command->Execute();
        command->result->status.store(status, std::memory_order_release);
        if (status == kIoSuccess)
        {
            IoCommand_CompleteWithSuccess(command);
            continue;
        }
        if (status == kIoShutdown)
            return count;

        IoChannel* channel = nullptr;
        if (status == kIoPending || status == kIoIncomplete)
            channel = command->MountedChannel();
        if (!channel)
        {
            IoCommand_Complete(command, status);
            continue;
        }

        // Commands without a priority go to the lowest level.
        const int32_t levelCount = channel->levelCount;
        if (command->priority < levelCount)
        {
            if (command->priority == -1)
                command->priority = levelCount - 1;
            IoPriorityQueue_Enqueue(&channel->levels[command->priority], command);
        }
    }
    return count;
}

// 0x826CD168
uint32_t AsyncCore_PollTransfers(AsyncCore* core)
{
    uint32_t count = 0;
    for (IoChannel* channel : core->channels)
        IoChannel_PollTransfers(channel, &count);
    for (IoChannel* channel : core->secondaryChannels)
    {
        if (IoChannel_PollTransfers(channel, &count) == kIoStopPolling)
            break;
    }
    return count;
}

// 0x826CD310
uint32_t AsyncCore_StartTransfers(AsyncCore* core)
{
    uint32_t count = 0;
    for (IoChannel* channel : core->channels)
        count += IoChannel_StartTransfers(channel);
    for (IoChannel* channel : core->secondaryChannels)
        count += IoChannel_StartTransfers(channel);
    return count;
}

// 0x826CE098
void AsyncCore_Cleanup(AsyncCore* core)
{
    std::lock_guard guard(core->lock);
    for (auto it = core->retiredFiles.begin(); it != core->retiredFiles.end();)
    {
        IoFile* file = *it;
        if (file->pendingCommands)
        {
            ++it;
            continue;
        }
        it = core->retiredFiles.erase(it);
        core->fileFactory->Destroy(file);
    }
}

// 0x826CD4B0
uint32_t AsyncCore_PostMountDevice(IoDevice* prototype)
{
    AsyncCore* core = g_asyncCore;
    uint32_t ownsResult = 0;
    IoResult* result = IoResult_Create(nullptr, &ownsResult, nullptr);

    auto* command = new MountDeviceCommand(nullptr, 0, -1, nullptr, nullptr, result, ownsResult, core);
    if (command)
    {
        command->device = prototype->Clone();
        String_CopyTruncated(command->name, sizeof(command->name), "DVD");
    }

    if (core->commands->Push(command, false))
        return AsyncIo_RejectCommand(core, command, nullptr, result);
    return 0;
}

// 0x826CD610
uint32_t AsyncCore_PostCreateChannel()
{
    AsyncCore* core = g_asyncCore;
    uint32_t ownsResult = 0;
    IoResult* result = IoResult_Create(nullptr, &ownsResult, nullptr);

    auto* command = new CreateChannelCommand(nullptr, 0, -1, nullptr, nullptr, result, ownsResult, core);
    if (command)
    {
        command->id = 0;
        command->levelCount = 5;
        command->maxTransferSize = 0x20000;
        command->sectorSize = 0x800;
        command->fixedCost = 0.11f;
        command->byteCost = 1.0f / 8388608.0f;
        command->costBudget = 0.15f;
        command->bufferCount = 2;
    }

    if (core->commands->Push(command, false))
        return AsyncIo_RejectCommand(core, command, nullptr, result);
    return 0;
}

// 0x826CD760
uint32_t AsyncCore_PostOpen(AsyncCore* core, IoFile* file, int32_t priority, IoCallback callback, void* userData,
                            IoResult** out)
{
    uint32_t ownsResult = 0;
    IoResult* result = IoResult_Create(out, &ownsResult, nullptr);

    auto* command =
        new OpenFileCommand(file, file->deviceIndex, priority, callback, userData, result, ownsResult, core);
    if (command)
        command->mode = 0;

    if (core->commands->Push(command, false))
        return AsyncIo_RejectCommand(core, command, out, result);
    return 0;
}

// 0x826CD878
uint32_t AsyncCore_PostClose(AsyncCore* core, IoFile* file, int32_t priority, IoCallback callback, void* userData,
                             IoResult** out)
{
    uint32_t ownsResult = 0;
    IoResult* result = IoResult_Create(out, &ownsResult, nullptr);

    auto* command =
        new CloseFileCommand(file, file->deviceIndex, priority, callback, userData, result, ownsResult, core);

    if (core->commands->Push(command, false))
        return AsyncIo_RejectCommand(core, command, out, result);
    return 0;
}

// 0x821B2620
uint32_t AsyncCore_PostRead(AsyncCore* core, IoFile* file, int32_t owner, uint32_t offset, uint32_t size,
                            void* buffer, void** outBuffer, uint32_t* outSize, int32_t priority,
                            IoCallback callback, void* userData, IoResult** out)
{
    uint32_t ownsResult = 0;
    IoResult* result = IoResult_Create(out, &ownsResult, buffer);
    if (buffer)
        result->buffer.store(buffer, std::memory_order_release);

    auto* command =
        new ReadFileCommand(file, file->deviceIndex, priority, callback, userData, result, ownsResult, core);
    if (command)
    {
        command->offset = offset;
        command->size = size;
        command->outBuffer = outBuffer;
        command->outSize = outSize;
        command->owner = owner;
        command->callerBuffer = result->buffer ? 1 : 0;
    }

    if (core->commands->Push(command, false))
        return AsyncIo_RejectCommand(core, command, out, result);
    return 0;
}

// 0x826CD988
void AsyncCore_ReleaseBuffer(AsyncCore* core, void* buffer, int32_t owner)
{
    if (owner != -1)
    {
        if (BundleReader* reader = core->bufferOwners[owner])
        {
            reader->FreeBuffer(buffer);
            return;
        }
    }
    IoFree(buffer);
}

// 0x826CDA20
uint32_t AsyncCore_MountDevice(AsyncCore* core, IoDevice* device, const char* name, uint32_t deviceIndex,
                               uint8_t channelId, IoResult* result)
{
    IoDeviceSlot& slot = core->devices[deviceIndex];
    if (slot.device)
    {
        result->status.store(kIoInvalidParameter, std::memory_order_release);
        return kIoInvalidParameter;
    }

    // Only an empty channel list fails; with no matching id the device mounts without a channel.
    IoChannel* lastChecked = nullptr;
    for (IoChannel* channel : core->channels)
    {
        lastChecked = channel;
        if (channel->id == channelId)
        {
            device->channel = channel;
            break;
        }
    }
    if (!lastChecked)
    {
        result->status.store(kIoInvalidDevice, std::memory_order_release);
        return kIoInvalidDevice;
    }

    if (name)
        String_CopyTruncated(slot.name, sizeof(slot.name), name);
    slot.device = device;
    return 0;
}

// 0x826CDB68
uint32_t AsyncCore_CreateChannel(AsyncCore* core, uint8_t id, uint8_t levelCount, uint32_t maxTransferSize,
                                 uint32_t sectorSize, float fixedCost, float byteCost, float costBudget,
                                 uint8_t bufferCount)
{
    auto* channel = new IoChannel(id, levelCount, maxTransferSize, sectorSize, fixedCost, byteCost, costBudget,
                                  core, bufferCount);
    if (!channel)
        return kIoNoMemory;
    core->channels.push_back(channel);
    return 0;
}

// 0x826CDD40
IoFile* AsyncCore_OpenFile(AsyncCore* core, const IoFileDesc& desc, uintptr_t openContext)
{
    std::lock_guard guard(core->lock);
    const uint32_t key = desc.Hash();
    auto [first, last] = core->openFiles.equal_range(key);
    for (auto it = first; it != last; ++it)
    {
        IoFile* file = it->second;
        if (file->Matches(desc))
        {
            ++file->openCount;
            return file;
        }
    }

    IoFile* file = core->fileFactory->Create(desc, openContext);
    ++file->openCount;
    core->openFiles.emplace(desc.Hash(), file);
    return file;
}

// 0x826CDEF8
void AsyncCore_CloseFile(AsyncCore* core, IoFile* file)
{
    std::lock_guard guard(core->lock);
    if (--file->openCount)
        return;

    auto [first, last] = core->openFiles.equal_range(file->Hash());
    for (auto it = first; it != last; ++it)
    {
        if (it->second == file)
        {
            core->openFiles.erase(it);
            core->retiredFiles.push_back(file);
            break;
        }
    }
}
