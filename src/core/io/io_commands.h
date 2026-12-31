#pragma once

#include <cstdint>

#include "core/io/io_command.h"
#include "core/io/io_file.h"

// vtable 0x821670CC
class CreateChannelCommand : public IoCommand
{
public:
    using IoCommand::IoCommand;

    uint32_t Execute() override;                         // 0x826D4620
    uint32_t StartTransfer(IoTransfer** transfer) override; // 0x826B9BC8, returns 0
    uint32_t PollTransfer(IoTransfer* transfer) override;   // 0x826B9BC8, returns 0
    uint32_t FinishTransfer(IoTransfer* transfer) override; // 0x826B9BC8, returns 0
    float Cost(const IoTransfer* previous) override;        // 0x8267AB60, returns 0
    uint32_t GetLoopStatus() override;                                // 0x826B9BC8, returns 0

    uint8_t id = 0;
    uint8_t levelCount = 0;
    uint32_t maxTransferSize = 0;
    uint32_t sectorSize = 0;
    float fixedCost = 0.0f;
    float byteCost = 0.0f;
    float costBudget = 0.0f;
    uint8_t bufferCount = 0;
};

// vtable 0x821670A8
class MountDeviceCommand : public IoCommand
{
public:
    using IoCommand::IoCommand;

    uint32_t Execute() override;                         // 0x826D4540
    uint32_t StartTransfer(IoTransfer** transfer) override; // 0x826B9BC8, returns 0
    uint32_t PollTransfer(IoTransfer* transfer) override;   // 0x826B9BC8, returns 0
    uint32_t FinishTransfer(IoTransfer* transfer) override; // 0x826B9BC8, returns 0
    float Cost(const IoTransfer* previous) override;        // 0x8267AB60, returns 0
    uint32_t GetLoopStatus() override;                                // 0x826B9BC8, returns 0

    IoDevice* device = nullptr;
    char name[kIoPathSize] = {};
    uint8_t channelId = 0;
};

// vtable 0x821670F0
class OpenFileCommand : public IoCommand
{
public:
    using IoCommand::IoCommand;

    uint32_t Execute() override;                         // 0x826D4668
    uint32_t StartTransfer(IoTransfer** transfer) override; // 0x826D4768
    uint32_t PollTransfer(IoTransfer* transfer) override;   // 0x826D4850
    uint32_t FinishTransfer(IoTransfer* transfer) override; // 0x826D48A8
    float Cost(const IoTransfer* previous) override;        // 0x826D4878
    uint32_t GetLoopStatus() override;                                // 0x826B9BC8, returns 0

    uint32_t mode = 0; // 0 opens for reading, 1 for writing
};

class BundleReader;

// vtable 0x82167114; 92 bytes. Reads whole sectors through the channel's staging buffers.
class ReadFileCommand : public IoCommand
{
public:
    using IoCommand::IoCommand;
    ~ReadFileCommand() override; // 0x826D4908

    uint32_t Execute() override;                         // 0x826D49F0
    uint32_t StartTransfer(IoTransfer** transfer) override; // 0x826D4A48
    uint32_t PollTransfer(IoTransfer* transfer) override;   // 0x826D4D38
    uint32_t FinishTransfer(IoTransfer* transfer) override; // 0x826D50E0
    float Cost(const IoTransfer* previous) override;        // 0x826D5088
    uint32_t GetLoopStatus() override;                                // 0x826B9BC8, returns 0

    BundleReader* Owner() const;
    void FreeResultBuffer();

    uint32_t offset = 0;
    uint32_t size = 0; // 0 reads the whole file
    uint32_t alignedOffset = 0;
    uint32_t alignedSize = 0; // from alignedOffset to offset + size
    void** outBuffer = nullptr;
    uint32_t* outSize = nullptr;
    uint32_t bytesStarted = 0;
    uint32_t bytesDone = 0;
    int32_t owner = -1;      // AsyncCore::bufferOwners slot that consumes the data, -1 for none
    void* state = nullptr;   // the owner's stream state
    uint32_t ownsBuffer = 0; // the command allocated result->buffer itself
    uint32_t callerBuffer = 0;
};

// vtable 0x82167138
class CloseFileCommand : public IoCommand
{
public:
    using IoCommand::IoCommand;

    uint32_t Execute() override;                         // 0x826D53D0
    uint32_t StartTransfer(IoTransfer** transfer) override; // 0x826D5440
    uint32_t PollTransfer(IoTransfer* transfer) override;   // 0x826D5540
    uint32_t FinishTransfer(IoTransfer* transfer) override; // 0x826D5568
    float Cost(const IoTransfer* previous) override;        // 0x826D4878
    uint32_t GetLoopStatus() override;                                // 0x826B9BC8, returns 0
};
