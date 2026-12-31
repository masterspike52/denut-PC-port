#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "game/multiplayer.h"
#include "game/net_message.h"

// A vehicle's block as its net object sends it, 52 bytes on the Xbox.
struct VehicleBlockListEntry
{
    uint32_t networkEnumIndex = 0; // 0x00, its network enum index
    uint32_t colour = 0;           // 0x04, its colour, 4 bits
    uint32_t orientation = 0;      // 0x08, its orientation, 5 bits
    uint32_t x = 0;                // 0x0C, x
    uint32_t y = 0;                // 0x10, y
    uint32_t z = 0;                // 0x14, z
    uint32_t unk18 = 0;
    uint8_t isSpecial = 0; // 0x1C, its network enum's isSpecialBlock: it sends netEnum
    uint32_t netEnum = 0;  // 0x20, its NetEnum value
    uint8_t hasNetObj = 0; // 0x24, its network enum's hasNetObj: it sends netObjKey
    NetObjKey netObjKey = kNoNetObjKey; // 0x26, its net object's
    uint32_t bitCount = 0; // 0x30, the bits it took when read
};

// vtable 0x82160F58, 36 bytes on the Xbox: a vehicle's blocks, each against the one before it. Its base vtable is
// 0x8210D5B0.
class VehicleBlockList : public NetFieldCounted
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    VehicleBlockList();
    ~VehicleBlockList(); // 0x825F51A0
    void Write(void* party, BitStream* stream) override; // 0x825F4780
    void Read(void* party, BitStream* stream) override; // 0x825F4C60
    int32_t GetType() override;                            // 0x826BAC58, 7
    std::string FormatText(int32_t html) override;            // 0x825F43B8, an html table
    void Destroy(int32_t flags) override;                  // 0x825F4318

    std::vector<VehicleBlockListEntry> blocks; // 0x08
    uint32_t bitCount = 0; // 0x20, the bits the last write or read took
};

VehicleBlockList* VehicleBlockList_Create(); // 0x824B70E8
