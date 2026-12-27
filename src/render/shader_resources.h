#pragma once

#include <cstdint>
#include <span>

namespace render
{
// What cmake/shaders.cmake put into the exe under this number, for as long as it runs. Empty when there's nothing.
std::span<const uint8_t> ShaderResource(uint16_t number);

// Has the system read the exe from the disk in one sweep, up to the end of this resource, instead of a bit wherever it's
// first used.
void ReadProgramAhead(uint16_t last);
} // namespace render
