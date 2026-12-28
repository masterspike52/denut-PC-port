#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

// Reads packs into memory, each once something in it is needed, or all: what loads wait for goes first, then the rest.
// They end up in the system's file cache: loads find them in memory, and the system can still take that back.
namespace assets
{
class PackTable;

void ReadAhead_Start(std::vector<std::filesystem::path> movies, const PackTable& packs); // the movies first
// Calls done once that part of a pack was read: at once, or later on the reading thread, which it mustn't hold up.
void ReadAhead_WhenRead(size_t file, uint64_t at, uint64_t bytes, std::function<void()> done);
void ReadAhead_WaitFor(size_t file, uint64_t at, uint64_t bytes);
} // namespace assets
