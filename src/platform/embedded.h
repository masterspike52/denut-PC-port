#pragma once

#include <cstdint>
#include <span>

// Files that cmake/embed.cmake puts into a program by number, for systems whose programs have no resources.
namespace platform
{
struct EmbeddedEntry
{
    uint16_t number;
    const uint8_t* start;
    const uint8_t* end;
};
std::span<const EmbeddedEntry> EmbeddedEntries(); // in the order they're in memory

std::span<const uint8_t> EmbeddedFile(uint16_t number); // empty when there's none

constexpr uint16_t kRegularFont = 901;
constexpr uint16_t kBoldFont = 902;
} // namespace platform
