#include "platform/embedded.h"

#include <algorithm>

namespace platform
{
std::span<const uint8_t> EmbeddedFile(uint16_t number)
{
    const std::span<const EmbeddedEntry> entries = EmbeddedEntries();
    const auto found = std::ranges::find(entries, number, &EmbeddedEntry::number);
    if (found == entries.end())
        return {};
    return {found->start, found->end};
}
} // namespace platform
