#include "render/shader_resources.h"

#include <sys/mman.h>
#include <unistd.h>

#include "platform/embedded.h"

namespace render
{
std::span<const uint8_t> ShaderResource(uint16_t number)
{
    return platform::EmbeddedFile(number);
}

// The code itself is read by the system in large pieces anyway, but nothing tells it of the files.
void ReadProgramAhead(uint16_t last)
{
    const std::span<const platform::EmbeddedEntry> entries = platform::EmbeddedEntries();
    const std::span<const uint8_t> resource = ShaderResource(last);
    if (entries.empty() || resource.empty())
        return;
    const auto page = static_cast<uintptr_t>(::sysconf(_SC_PAGESIZE));
    const uintptr_t start = reinterpret_cast<uintptr_t>(entries.front().start) & ~(page - 1);
    const uintptr_t end = reinterpret_cast<uintptr_t>(resource.data() + resource.size());
    if (start < end)
        ::madvise(reinterpret_cast<void*>(start), end - start, MADV_WILLNEED);
}
} // namespace render
