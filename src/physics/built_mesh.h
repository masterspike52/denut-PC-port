#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// What a level collides with, built by the installer as it takes long.
namespace physics
{
// Of 16-bit indices, three for each triangle, and vertices of three floats. Empty for a mesh that takes no time.
std::vector<uint8_t> BuildMesh(std::span<const uint8_t> indices, std::span<const uint8_t> vertices);
// Has a shape of the same triangles use it. The last few are kept.
void KeepMesh(const void* data, std::size_t size);
} // namespace physics
