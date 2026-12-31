#include "core/io/io_channel.h"

#include <algorithm>

#include "core/io/async_core.h"
#include "core/io/io_command.h"
#include "core/io/io_device.h"
#include "core/io/io_file.h"
#include "core/memory.h"

// 0x826D57F8
void IoPriorityQueue_Enqueue(IoPriorityQueue* queue, IoCommand* command)
{
    std::list<IoCommand*>& commands = queue->commands;
    IoFile* file = command->file;
    if (!file)
    {
        commands.push_back(command);
        return;
    }

    auto it = commands.begin();
    if (it != commands.end())
    {
        IoCommand* previous = *it;
        ++it;
        // Behind the head of the sweep: skip the rest of the current ascending run first.
        if (it != commands.end() && file->Compare(previous->file) < 0)
        {
            while (it != commands.end())
            {
                IoCommand* current = *it;
                if (current->file->Compare(previous->file) < 0)
                    break;
                previous = current;
                ++it;
            }
        }
    }

    for (; it != commands.end(); ++it)
    {
        if (file->Compare((*it)->file) < 0)
        {
            commands.insert(it, command);
            return;
        }
    }
    commands.push_back(command);
}

// 0x826D5B10
void IoPriorityQueue_PopFront(IoPriorityQueue* queue)
{
    if (!queue->commands.empty())
        queue->commands.pop_front();
}

// 0x826D38D0
IoChannel::IoChannel(uint8_t id_, uint8_t levelCount_, uint32_t maxTransferSize_, uint32_t sectorSize_,
                     float fixedCost_, float byteCost_, float costBudget_, AsyncCore* core_, uint8_t bufferCount_)
    : levels(levelCount_), maxTransferSize(maxTransferSize_), sectorSize(sectorSize_), costBudget(costBudget_),
      fixedCost(fixedCost_), byteCost(byteCost_), core(core_), levelCount(levelCount_), id(id_),
      bufferCount(bufferCount_)
{
    bufferMemory = static_cast<uint8_t*>(IoAlloc(bufferCount * maxTransferSize));
    freeBuffers.reserve(bufferCount);
    for (uint32_t i = 0; i < bufferCount; ++i)
        freeBuffers.push_back(bufferMemory + maxTransferSize * i);
}

// 0x826D41C0
uint8_t* IoChannel_AcquireBuffer(IoChannel* channel)
{
    if (channel->freeBuffers.empty())
        return nullptr;
    uint8_t* buffer = channel->freeBuffers.back();
    channel->freeBuffers.pop_back();
    return buffer;
}

// 0x826D42A8
void IoChannel_ReleaseBuffer(IoChannel* channel, void* buffer)
{
    channel->freeBuffers.push_back(static_cast<uint8_t*>(buffer));
}

// 0x826D3FA0
uint32_t IoChannel_StartTransfers(IoChannel* channel)
{
    uint32_t count = 0;
    float cost = 0.0f;
    const IoTransfer* previous = nullptr;
    for (IoTransfer* transfer : channel->transfers)
    {
        ++count;
        cost += transfer->command->Cost(previous);
        previous = transfer;
    }

    for (uint32_t level = 0; level < channel->levelCount; ++level)
    {
        IoPriorityQueue& queue = channel->levels[level];
        while (!queue.commands.empty() && cost < channel->costBudget)
        {
            IoCommand* command = queue.commands.front();
            ++count;

            // A command that needs several transfers stays at the front and reports 997 per transfer.
            IoTransfer* transfer = nullptr;
            const uint32_t status = command->StartTransfer(&transfer);
            if (status == kIoIncomplete)
                return count;
            if (status == kIoPending)
            {
                cost += command->Cost(transfer);
                continue;
            }
            if (status != kIoSuccess)
            {
                if (channel->core->errorHook)
                    channel->core->errorHook(command->result);
                IoCommand_Complete(command, status);
            }
            if (!command->dequeued)
            {
                command->dequeued = 1;
                IoPriorityQueue_PopFront(&queue);
            }
        }
    }
    return count;
}

// 0x826D3D20
uint32_t IoChannel_PollTransfers(IoChannel* channel, uint32_t* count)
{
    for (auto it = channel->transfers.begin(); it != channel->transfers.end();)
    {
        IoTransfer* transfer = *it;
        ++*count;
        IoCommand* command = transfer->command;
        IoDevice* device = command->MountedDevice();
        const uint32_t pollStatus = command->PollTransfer(transfer);
        transfer->status = pollStatus;
        ++it;
        if (pollStatus == kIoPending || pollStatus == kIoIncomplete)
            continue;

        const uint32_t status = command->FinishTransfer(transfer);
        if (device)
        {
            device->channel->transfers.remove(transfer);
            device->FinishTransfer(transfer);
            IoFree(transfer);
        }
        else
        {
            channel->transfers.remove(transfer);
            Mem_Free(transfer);
        }

        const uint32_t loopStatus = command->GetLoopStatus();
        if (status == kIoSuccess)
        {
            IoCommand_CompleteWithSuccess(command);
            if (command->ownsResult && command->result)
                IoResult_Delete(command->result);
            delete command;
        }
        else if (status != kIoPending && status != kIoIncomplete)
        {
            IoCommand_Complete(command, status);
            if (command->ownsResult && command->result)
                IoResult_Delete(command->result);
            delete command;
            return status;
        }

        if (loopStatus == kIoStopPolling)
            return kIoStopPolling;
    }
    return 0;
}
