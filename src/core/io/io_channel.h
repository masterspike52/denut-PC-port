#pragma once

#include <cstdint>
#include <list>
#include <vector>

#include "core/io/io_alloc.h"

class AsyncCore;
class IoCommand;
struct IoTransfer;

// 0x826D5778 constructs it. 28 bytes: one priority level's waiting commands, kept in elevator order by file sort key.
struct IoPriorityQueue
{
    std::list<IoCommand*> commands;
};

void IoPriorityQueue_Enqueue(IoPriorityQueue* queue, IoCommand* command); // 0x826D57F8
void IoPriorityQueue_PopFront(IoPriorityQueue* queue);                    // 0x826D5B10

// 92 bytes. Owns the transfers in flight and the staging buffers for one device.
class IoChannel : public IoAllocated
{
public:
    IoChannel(uint8_t id, uint8_t levelCount, uint32_t maxTransferSize, uint32_t sectorSize, float fixedCost,
              float byteCost, float costBudget, AsyncCore* core, uint8_t bufferCount); // 0x826D38D0

    std::vector<IoPriorityQueue> levels;
    std::list<IoTransfer*> transfers;
    uint32_t maxTransferSize;
    uint32_t sectorSize;
    float costBudget; // transfers keep starting until their summed cost reaches this
    float fixedCost;  // per-request cost
    float byteCost;   // per-byte cost
    AsyncCore* core;
    uint8_t levelCount;
    uint8_t id;
    uint8_t bufferCount;
    uint8_t* bufferMemory;
    std::vector<uint8_t*> freeBuffers;
    uint32_t unk58 = 0;
};

uint8_t* IoChannel_AcquireBuffer(IoChannel* channel);                 // 0x826D41C0, nullptr when none are free
void IoChannel_ReleaseBuffer(IoChannel* channel, void* buffer);       // 0x826D42A8
uint32_t IoChannel_StartTransfers(IoChannel* channel);                 // 0x826D3FA0
uint32_t IoChannel_PollTransfers(IoChannel* channel, uint32_t* count); // 0x826D3D20
