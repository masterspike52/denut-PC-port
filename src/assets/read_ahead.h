#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

// Reads the pack before anything asks for it: first what loads wait for, in one sweep over the disk, else the next part.
// It ends up in the system's file cache: loads find it in memory, and the system can still take that back.
namespace assets
{
void ReadAhead_Start(std::vector<std::filesystem::path> movies, const std::filesystem::path& pack); // the movies first
// Calls done once that part of the pack was read: at once, or later on the reading thread, which it mustn't hold up.
void ReadAhead_WhenRead(uint64_t at, uint64_t bytes, std::function<void()> done);
void ReadAhead_WaitFor(uint64_t at, uint64_t bytes);
} // namespace assets
