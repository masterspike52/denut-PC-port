#include "core/io/io_command.h"

#include <new>

#include "core/io/async_core.h"
#include "core/io/io_device.h"
#include "core/io/io_file.h"

// 0x821B24B0
IoResult* IoResult_Create(IoResult** out, uint32_t* ownedByCommand, void* buffer)
{
    auto* result = new (IoAlloc(sizeof(IoResult))) IoResult{};
    result->status.store(kIoIncomplete);

    if (buffer)
        result->buffer.store(buffer, std::memory_order_release);

    if (out)
    {
        *out = result;
        *ownedByCommand = 0;
    }
    else
    {
        *ownedByCommand = 1;
    }
    return result;
}

// 0x82294618
void IoResult_Free_82294618(IoResult* result)
{
    IoFree(result);
}

// 0x822765E0
IoCommand::IoCommand(IoFile* file_, uint32_t deviceIndex_, int32_t priority_, IoCallback callback_,
                     void* userData_, IoResult* result_, uint32_t ownsResult_, AsyncCore* core_)
    : deviceIndex(deviceIndex_), file(file_), callback(callback_), userData(userData_), result(result_),
      ownsResult(ownsResult_), priority(priority_), core(core_), completed(0), dequeued(0)
{
    if (file)
        ++file->pendingCommands;
}

// 0x826D3750
IoChannel* IoCommand::MountedChannel()
{
    return core->devices[deviceIndex].device->channel;
}

// 0x826D38B8
IoDevice* IoCommand::MountedDevice()
{
    return core->devices[deviceIndex].device;
}

// 0x826D3818
void IoCommand_Complete(IoCommand* command, uint32_t status)
{
    if (command->completed)
        return;

    command->result->status.store(status, std::memory_order_release);
    if (command->callback)
        command->callback(command->result, command->userData);
    if (command->file)
        --command->file->pendingCommands;
    command->result->state.store(kIoResultComplete, std::memory_order_release);
    command->completed = 1;
}

// 0x826D3770
void AsyncCore_util_826D3770(IoCommand* command)
{
    IoCommand_Complete(command, kIoSuccess);
}

// 0x826CDCC8
uint32_t AsyncIo_RejectCommand(AsyncCore*, IoCommand* command, IoResult** callerResult, IoResult* result)
{
    if (callerResult)
        result->status.store(kIoShutdown, std::memory_order_release);
    else if (result)
        IoResult_Free_82294618(result);

    delete command;
    return kIoShutdown;
}
