#pragma once

#include <cstdint>

#include "core/io/io_alloc.h"

class IoChannel;
class IoCommand;
class IoFile;
struct IoResult;

// A transfer in flight on a channel. The device's per-transfer state is stored right after it.
struct IoTransfer
{
    IoFile* file;
    IoResult* result;
    uint32_t offset;
    uint32_t size;
    void* buffer;
    void* state;
    uint32_t status;
    IoCommand* command;
};

// Base vtable 0x82167160: the destructor and pure virtual slots.
class IoDevice : public IoAllocated
{
public:
    virtual ~IoDevice() = default; // 0x826D55C8
    virtual uint32_t GetSize(IoFile* file, uint32_t* size) = 0;
    virtual uint32_t OpenRead(IoTransfer* transfer) = 0;
    virtual uint32_t PollOpen(IoTransfer* transfer) = 0;
    virtual uint32_t OpenWrite(IoTransfer* transfer) = 0;
    virtual uint32_t CheckOpen(IoTransfer* transfer) = 0;
    virtual uint32_t Close(IoTransfer* transfer) = 0;
    virtual uint32_t PollClose(IoTransfer* transfer) = 0;
    virtual uint32_t Read(IoTransfer* transfer) = 0;
    virtual uint32_t GetReadResult(IoTransfer* transfer) = 0;
    virtual uint32_t Write(IoTransfer* transfer) = 0;
    virtual uint32_t Poll(IoTransfer* transfer) = 0;
    virtual uint32_t Delete(IoTransfer* transfer) = 0;
    virtual uint32_t PollDelete(IoTransfer* transfer) = 0;
    virtual uint32_t TransferStateSize() = 0;
    virtual void FinishTransfer(IoTransfer* transfer) = 0;
    virtual IoDevice* Clone() = 0;

    IoChannel* channel = nullptr; // set when the device is mounted
};

uint32_t IoDevice_AllocTransfer(IoDevice* device, IoTransfer** transfer); // 0x826D5650

// vtable 0x82167000. Files open as root + path, with overlapped reads and writes.
class DvdDevice : public IoDevice
{
public:
    DvdDevice(const char* root, uint32_t unk0C);

    uint32_t GetSize(IoFile* file, uint32_t* size) override; // 0x826CF8C0
    uint32_t OpenRead(IoTransfer* transfer) override;        // 0x826CF910
    uint32_t PollOpen(IoTransfer* transfer) override;        // 0x826CF9C0
    uint32_t OpenWrite(IoTransfer* transfer) override;       // 0x826CFA28
    uint32_t CheckOpen(IoTransfer* transfer) override;       // 0x826CFAD8
    uint32_t Close(IoTransfer* transfer) override;           // 0x826CFB00
    uint32_t PollClose(IoTransfer* transfer) override;             // 0x826B9BC8, returns 0
    uint32_t Read(IoTransfer* transfer) override;            // 0x826CFB88
    uint32_t GetReadResult(IoTransfer* transfer) override;   // 0x826CFC90
    uint32_t Write(IoTransfer* transfer) override;           // 0x826CFCE8
    uint32_t Poll(IoTransfer* transfer) override;            // 0x826CFE00
    uint32_t Delete(IoTransfer* transfer) override;          // 0x826CFE80
    uint32_t PollDelete(IoTransfer* transfer) override;            // 0x826B9BC8, returns 0
    uint32_t TransferStateSize() override;                   // 0x826C21E8
    void FinishTransfer(IoTransfer* transfer) override;      // 0x826CFED8
    IoDevice* Clone() override;                              // 0x826CFF20

    const char* root;
    uint32_t unk0C;
};
