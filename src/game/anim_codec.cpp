#include "game/anim_codec.h"

#include <cstring>
#include <initializer_list>

#include "core/caff.h"

const char kAnimCodecNames[kAnimCodecCount][24] = { // 0x82D7BC80
    "QUAT_BITSTREAM",   "BITSTREAM",   "QUAT_UNCOMPRESSED", "UNCOMPRESSED",
    "QUAT_BITSTREAM32", "BITSTREAM32", "QUAT_VARIABLE",     "VARIABLE",
};

// 0x829FA4C0
uint16_t AnimCodec_FromName(const char* name)
{
    for (uint16_t i = 0; i < kAnimCodecCount; ++i)
    {
        if (std::strcmp(kAnimCodecNames[i], name) == 0)
            return i;
    }
    return 0;
}

// 0x829FA1E0. The type is unused.
int32_t Animation_Init(const char*, void* anim)
{
    auto* header = static_cast<AnimHeader*>(anim);
    if (std::strcmp(header->version, "19.12.06.0036") != 0)
        return 1;
    for (uint32_t address : {header->boneBlock, header->channelBlock, header->switchBlock})
    {
        auto* codec = reinterpret_cast<AnimCodecDesc*>(Caff_Pointer(address));
        codec->codec = AnimCodec_FromName(codec->name);
    }
    return 0;
}
