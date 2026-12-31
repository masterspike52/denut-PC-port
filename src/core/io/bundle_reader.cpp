#include "core/io/bundle_reader.h"

#include <cstring>

#include "core/caff.h"
#include "core/io/io_command.h"

namespace
{
constexpr uint32_t kFunctionFailed = 1627; // ERROR_FUNCTION_FAILED
} // namespace

// 0x826B9BC8
uint32_t BundleReader::OnReadStarted(void*, IoFile*, uint32_t, void*, IoResult*)
{
    return 0;
}

// 0x826CF698
uint32_t BundleReader::Feed(void* state, const void* data, uint32_t size, IoFile*, IoResult*)
{
    const uint32_t status = CaffStream_Feed(static_cast<CaffStream*>(state), data, size);
    if (status < 2 || status == kCaffStreamDone)
        return 0;
    return kFunctionFailed;
}

// 0x826CF6E8
uint32_t BundleReader::Finish(void* state, IoFile*, IoResult* result)
{
    Caff* caff = nullptr;
    auto* stream = static_cast<CaffStream*>(state);
    CaffStream_GetCaff(stream, &caff);
    result->buffer.store(caff, std::memory_order_release);
    if (CaffStream_GetStatus(stream) != kCaffStreamDone)
        return kFunctionFailed;

    result->size.store(Caff_SectionSize(caff, ".data"), std::memory_order_release);
    result->gpuSize.store(Caff_SectionSize(caff, ".gpu"), std::memory_order_release);
    return 0;
}

// 0x826B9BD0
uint32_t BundleReader::vf4()
{
    return 1;
}

// 0x826CF788
void BundleReader::FreeBuffer(void* buffer)
{
    Caff_Free(static_cast<Caff*>(buffer));
}

// 0x826CF790
BundleReader* BundleReader::Clone()
{
    return new BundleReader;
}

// 0x826CF810
void* BundleReader::Begin(void* userData, const void*, uint32_t)
{
    auto* state = static_cast<CaffStream*>(IoAlloc(CaffStream_Size()));
    std::memset(state, 0, CaffStream_Size());
    CaffStream_Init(state, nullptr, userData);
    return state;
}

// 0x826CF220
void BundleReader::Release(void* state)
{
    IoFree(state);
}
