#include "xam/text.h"

#include <cstdint>

namespace xam
{
namespace
{
constexpr char32_t kReplacement = 0xFFFD;

bool IsHighSurrogate(char32_t unit)
{
    return unit >= 0xD800 && unit < 0xDC00;
}

bool IsLowSurrogate(char32_t unit)
{
    return unit >= 0xDC00 && unit < 0xE000;
}
} // namespace

std::string ToUtf8(std::u16string_view text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); ++i)
    {
        char32_t code = text[i];
        if (IsHighSurrogate(code) && i + 1 < text.size() && IsLowSurrogate(text[i + 1]))
            code = 0x10000 + ((code - 0xD800) << 10) + (text[++i] - 0xDC00);
        else if (IsHighSurrogate(code) || IsLowSurrogate(code))
            code = kReplacement;

        if (code < 0x80)
        {
            out += static_cast<char>(code);
        }
        else if (code < 0x800)
        {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
        else if (code < 0x10000)
        {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
        else
        {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }
    return out;
}

std::u16string ToUtf16(std::string_view text)
{
    std::u16string out;
    for (size_t i = 0; i < text.size();)
    {
        const auto first = static_cast<uint8_t>(text[i++]);
        size_t more = 0; // the bytes that follow it
        char32_t code = first;
        if ((first & 0xE0) == 0xC0)
            more = 1;
        else if ((first & 0xF0) == 0xE0)
            more = 2;
        else if ((first & 0xF8) == 0xF0)
            more = 3;
        else if (first >= 0x80)
            code = kReplacement;
        if (more)
            code &= 0x3Fu >> more;
        for (; more; --more)
        {
            if (i == text.size() || (static_cast<uint8_t>(text[i]) & 0xC0) != 0x80)
            {
                code = kReplacement;
                break;
            }
            code = (code << 6) | (static_cast<uint8_t>(text[i++]) & 0x3F);
        }
        if (code > 0x10FFFF || IsHighSurrogate(code) || IsLowSurrogate(code))
            code = kReplacement;
        if (code >= 0x10000)
        {
            out += static_cast<char16_t>(0xD800 + ((code - 0x10000) >> 10));
            out += static_cast<char16_t>(0xDC00 + ((code - 0x10000) & 0x3FF));
        }
        else
        {
            out += static_cast<char16_t>(code);
        }
    }
    return out;
}

std::u16string FromWide(const wchar_t* text, size_t capacity)
{
    std::u16string out;
    for (size_t i = 0; i < capacity && text[i]; ++i)
        out += static_cast<char16_t>(text[i]);
    return out;
}

void CopyWide(std::u16string_view text, wchar_t* out, size_t capacity)
{
    for (size_t i = 0; i < capacity; ++i)
        out[i] = i < text.size() && i + 1 < capacity ? static_cast<wchar_t>(text[i]) : L'\0';
}
} // namespace xam
