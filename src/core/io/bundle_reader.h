#pragma once

#include <atomic>
#include <cstdint>

#include "core/io/io_alloc.h"

class IoFile;
struct IoResult;

// Base vtable 0x82113640, this class's 0x82166F78. Streams Caff containers in as reads complete.
class BundleReader : public IoAllocated
{
public:
    virtual ~BundleReader() = default; // 0x826CF610
    virtual uint32_t OnReadStarted(void* state, IoFile* file, uint32_t size, void* userData,
                         IoResult* result); // 0x826B9BC8, returns 0
    virtual uint32_t Feed(void* state, const void* data, uint32_t size, IoFile* file,
                          IoResult* result);                                // 0x826CF698
    virtual uint32_t Finish(void* state, IoFile* file, IoResult* result);  // 0x826CF6E8
    virtual uint32_t vf4();                                                // 0x826B9BD0, returns 1
    virtual void FreeBuffer(void* buffer);                                 // 0x826CF788
    virtual BundleReader* Clone();                                         // 0x826CF790
    virtual void* Begin(void* userData, const void* data, uint32_t size); // 0x826CF810
    virtual void Release(void* state);                                     // 0x826CF220
};
