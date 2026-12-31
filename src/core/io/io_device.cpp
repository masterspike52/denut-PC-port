#include "core/io/io_device.h"

#include <cstring>

#include "core/io/io_channel.h"
#include "core/io/io_command.h"
#include "core/io/io_file.h"
#include "core/string_util.h"
#include "platform/platform.h"

namespace
{
platform::FileOp* TransferOp(IoTransfer* transfer)
{
    return static_cast<platform::FileOp*>(transfer->state);
}

uint32_t AlignToSector(const DvdDevice* device, uint32_t size)
{
    const uint32_t sector = device->channel->sectorSize;
    return (size + sector - 1) & ~(sector - 1);
}

// Records the open's error in the result and returns it, as each failing open does.
uint32_t FailTransfer(IoTransfer* transfer)
{
    transfer->result->status.store(platform::LastError(), std::memory_order_release);
    return platform::LastError();
}
} // namespace

// 0x826D5650
uint32_t IoDevice_AllocTransfer(IoDevice* device, IoTransfer** transfer)
{
    const uint32_t stateSize = device->TransferStateSize();
    auto* created = static_cast<IoTransfer*>(IoAlloc(sizeof(IoTransfer) + stateSize));
    *transfer = created;
    created->state = created + 1;
    std::memset(created->state, 0, stateSize);
    device->channel->transfers.push_back(created);
    return 0;
}

DvdDevice::DvdDevice(const char* root_, uint32_t unk0C_) : root(root_), unk0C(unk0C_)
{
}

// 0x826CF8C0
uint32_t DvdDevice::GetSize(IoFile* file, uint32_t* size)
{
    *size = platform::FileSize(file->handle);
    return *size == 0xFFFFFFFF ? platform::LastError() : 0;
}

// 0x826CF910
uint32_t DvdDevice::OpenRead(IoTransfer* transfer)
{
    IoFile* file = transfer->file;
    char path[264];
    String_Printf(path, sizeof(path), "%s%s", root, file->path);
    void* handle = platform::FileOpen(path, platform::FileMode::Read);
    file->handle.store(handle);
    return handle ? 0 : FailTransfer(transfer);
}

// 0x826CF9C0
uint32_t DvdDevice::PollOpen(IoTransfer* transfer)
{
    IoFile* file = transfer->file;
    void* handle = file->handle;
    if (!handle)
        return transfer->result->status;
    file->size.store(platform::FileSize(handle));
    return 0;
}

// 0x826CFA28
uint32_t DvdDevice::OpenWrite(IoTransfer* transfer)
{
    IoFile* file = transfer->file;
    char path[264];
    String_Printf(path, sizeof(path), "%s%s", root, file->path);
    void* handle = platform::FileOpen(path, platform::FileMode::Write);
    file->handle.store(handle);
    return handle ? 0 : FailTransfer(transfer);
}

// 0x826CFAD8
uint32_t DvdDevice::CheckOpen(IoTransfer* transfer)
{
    return transfer->command->file->handle ? 0 : 6; // ERROR_INVALID_HANDLE
}

// 0x826CFB00
uint32_t DvdDevice::Close(IoTransfer* transfer)
{
    IoFile* file = transfer->file;
    const bool closed = platform::FileClose(file->handle);
    file->handle.store(nullptr);
    return closed ? 0 : FailTransfer(transfer);
}

// 0x826B9BC8
uint32_t DvdDevice::PollClose(IoTransfer*)
{
    return 0;
}

// 0x826CFFC0 formats a message for the debugger; the port leaves it and its calls in Read and Write out.

// 0x826CFB88. The Xbox build also logs synchronous and zero-byte reads here.
uint32_t DvdDevice::Read(IoTransfer* transfer)
{
    IoFile* file = transfer->file;
    platform::FileOp* op = TransferOp(transfer);
    const uint32_t size = AlignToSector(this, transfer->size);
    platform::FileOpBegin(op, file->baseOffset + transfer->offset);

    uint32_t bytesRead = 0;
    if (!platform::FileRead(file->handle, transfer->buffer, size, &bytesRead, op))
        return platform::LastError();
    if (bytesRead)
        return 0;

    const uint32_t error = platform::LastError();
    transfer->result->status.store(error, std::memory_order_release);
    const uint32_t status = transfer->result->status;
    if (status && status != kIoPending && status != kIoIncomplete)
        return platform::LastError();
    return 0;
}

// 0x826CFC90
uint32_t DvdDevice::GetReadResult(IoTransfer* transfer)
{
    if (platform::FileOpResult(transfer->file->handle, TransferOp(transfer)))
        return 0;
    const uint32_t error = platform::LastError();
    return error == 38 ? 0 : platform::LastError(); // ERROR_HANDLE_EOF
}

// 0x826CFCE8. The Xbox build also logs synchronous writes here.
uint32_t DvdDevice::Write(IoTransfer* transfer)
{
    IoFile* file = transfer->file;
    platform::FileOp* op = TransferOp(transfer);
    const uint32_t offset = file->baseOffset + transfer->offset;
    const uint32_t size = AlignToSector(this, transfer->size);

    const uint32_t fileSize = platform::FileSize(file->handle);
    const uint32_t end = size + offset;
    if (fileSize < end)
    {
        if (!platform::FileSetPointer(file->handle, end))
            return platform::LastError();
        if (!platform::FileSetEnd(file->handle))
            return platform::LastError();
    }

    platform::FileOpBegin(op, offset);
    if (!platform::FileSetPointer(file->handle, offset))
        return platform::LastError();

    uint32_t written = 0;
    const auto* source = static_cast<const uint8_t*>(transfer->buffer) + transfer->offset;
    if (!platform::FileWrite(file->handle, source, size, &written, op))
        return platform::LastError();
    return 0;
}

// 0x826CFE00
uint32_t DvdDevice::Poll(IoTransfer* transfer)
{
    platform::FileOp* op = TransferOp(transfer);
    if (!platform::FileOpIsDone(op))
        return kIoPending;
    if (platform::FileOpResult(transfer->file->handle, op))
        return 0;
    return platform::LastError();
}

// 0x826CFE80
uint32_t DvdDevice::Delete(IoTransfer* transfer)
{
    char path[264];
    String_Printf(path, sizeof(path), "%s%s", root, transfer->file->path);
    return platform::FileDelete(path) ? 0 : platform::LastError();
}

// 0x826B9BC8
uint32_t DvdDevice::PollDelete(IoTransfer*)
{
    return 0;
}

// 0x826C21E8. The Xbox OVERLAPPED is 20 bytes; the platform op is bigger.
uint32_t DvdDevice::TransferStateSize()
{
    return sizeof(platform::FileOp);
}

// 0x826CFED8
void DvdDevice::FinishTransfer(IoTransfer* transfer)
{
    platform::FileOp* op = TransferOp(transfer);
    if (platform::FileOpHasEvent(op))
        platform::FileOpEnd(op);
}

// 0x826CFF20
IoDevice* DvdDevice::Clone()
{
    return new DvdDevice(root, unk0C);
}
