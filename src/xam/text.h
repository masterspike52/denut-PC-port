#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// The game's texts are UTF-16, and the port's own files UTF-8. A damaged character comes out as U+FFFD.
namespace xam
{
std::string ToUtf8(std::u16string_view text);
std::u16string ToUtf16(std::string_view text);

std::u16string FromWide(const char16_t* text, size_t capacity); // up to its null or the capacity
// Cut to fit with its null; the rest of the array is zeroed.
void CopyWide(std::u16string_view text, char16_t* out, size_t capacity);
} // namespace xam
