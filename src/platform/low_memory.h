#pragma once

#include <cstddef>

// The part of the low heap that each system does its own way.
namespace platform::low_memory
{
// Sets aside the largest free part of the low range (platform/low_address.h), up to most bytes, without using memory
// yet; null when there's none.
void* Reserve(size_t most, size_t* size);
bool Commit(void* start, size_t size); // makes a part of it usable, and zeroed
} // namespace platform::low_memory
