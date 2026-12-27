#include "render/shader_resources.h"

#include <windows.h>

namespace render
{
std::span<const uint8_t> ShaderResource(uint16_t number)
{
    const HRSRC place = ::FindResourceW(nullptr, MAKEINTRESOURCEW(number), MAKEINTRESOURCEW(10)); // RT_RCDATA
    const HGLOBAL data = place ? ::LoadResource(nullptr, place) : nullptr;
    if (!data)
        return {};
    return {static_cast<const uint8_t*>(::LockResource(data)), ::SizeofResource(nullptr, place)};
}

void ReadProgramAhead(uint16_t last)
{
    auto* const start = reinterpret_cast<uint8_t*>(::GetModuleHandleW(nullptr));
    const std::span<const uint8_t> resource = ShaderResource(last);
    if (resource.empty())
        return;
    WIN32_MEMORY_RANGE_ENTRY range = {start, static_cast<size_t>(resource.data() + resource.size() - start)};
    ::PrefetchVirtualMemory(::GetCurrentProcess(), 1, &range, 0);
}
} // namespace render
