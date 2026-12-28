#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Inlined at every use: copies until the NUL or the end of dest, which then gets a NUL.
inline void String_CopyTruncated(char* dest, size_t size, const char* src)
{
    char* out = dest;
    char* const end = dest + size;
    while (out < end)
    {
        const char c = *src++;
        *out++ = c;
        if (!c)
            break;
    }
    if (out == end)
        out[-1] = '\0';
}

// The CRT's wcslen.
inline size_t WString_Length(const char16_t* text)
{
    size_t length = 0;
    while (text[length])
        ++length;
    return length;
}

// lstrcmpW, compared by code unit here.
inline int WString_Compare(const char16_t* a, const char16_t* b)
{
    while (*a && *a == *b)
    {
        ++a;
        ++b;
    }
    return static_cast<int>(*a) - static_cast<int>(*b);
}

// The CRT's wcsncmp.
inline int WString_CompareN(const char16_t* a, const char16_t* b, size_t count)
{
    for (; count; --count, ++a, ++b)
    {
        if (*a != *b || !*a)
            return static_cast<int>(*a) - static_cast<int>(*b);
    }
    return 0;
}

// The CRT's wcschr.
inline char16_t* WString_FindChar(char16_t* text, char16_t c)
{
    for (; *text; ++text)
    {
        if (*text == c)
            return text;
    }
    return c ? nullptr : text;
}

// As wcscpy_s: text that doesn't fit leaves dest empty.
inline void WString_CopyS(char16_t* dest, size_t size, const char16_t* src)
{
    if (!size)
        return;
    const size_t length = WString_Length(src);
    if (length >= size)
    {
        *dest = u'\0';
        return;
    }
    for (size_t i = 0; i <= length; ++i)
        dest[i] = src[i];
}

// As wcsncpy_s: at most count characters, then a NUL; when that doesn't fit, dest is left empty.
inline void WString_CopyN(char16_t* dest, size_t size, const char16_t* src, size_t count)
{
    if (!size)
        return;
    size_t length = 0;
    while (length < count && src[length])
        ++length;
    if (length >= size)
    {
        *dest = u'\0';
        return;
    }
    for (size_t i = 0; i < length; ++i)
        dest[i] = src[i];
    dest[length] = u'\0';
}

// As wcscat_s: text that doesn't fit leaves dest empty.
inline void WString_AppendS(char16_t* dest, size_t size, const char16_t* src)
{
    size_t used = 0;
    while (used < size && dest[used])
        ++used;
    if (used == size)
    {
        if (size)
            *dest = u'\0';
        return;
    }
    const size_t length = WString_Length(src);
    if (used + length >= size)
    {
        *dest = u'\0';
        return;
    }
    for (size_t i = 0; i <= length; ++i)
        dest[used + i] = src[i];
}

// As _stricmp and _strnicmp in the C locale.
inline int String_CompareCaseless(const char* a, const char* b, size_t count = SIZE_MAX)
{
    const auto lower = [](char c) {
        const auto code = static_cast<unsigned char>(c);
        return code >= 'A' && code <= 'Z' ? code + ('a' - 'A') : static_cast<int>(code);
    };
    for (; count; --count, ++a, ++b)
    {
        if (lower(*a) != lower(*b) || !*a)
            return lower(*a) - lower(*b);
    }
    return 0;
}

// As _wcsicmp in the C locale.
inline int WString_CompareCaseless(const char16_t* a, const char16_t* b)
{
    const auto lower = [](char16_t c) { return c >= u'A' && c <= u'Z' ? c + (u'a' - u'A') : static_cast<int>(c); };
    while (*a && lower(*a) == lower(*b))
    {
        ++a;
        ++b;
    }
    return lower(*a) - lower(*b);
}

// As StdWString_Split (0x8268B520): the runs between delimiters, none for empty text.
inline std::vector<std::u16string> WString_Split(const std::u16string& text, const std::u16string& delimiters)
{
    std::vector<std::u16string> parts;
    if (text.empty())
        return parts;
    if (delimiters.empty())
    {
        parts.push_back(text);
        return parts;
    }
    size_t start = 0;
    for (;;)
    {
        const size_t found = text.find_first_of(delimiters, start);
        if (found == std::u16string::npos)
        {
            parts.push_back(text.substr(start));
            return parts;
        }
        if (found != start)
            parts.push_back(text.substr(start, found - start));
        start = text.find_first_not_of(delimiters, found);
        if (start == std::u16string::npos)
            return parts;
    }
}

char* String_AppendTruncated(char* dest, size_t size, const char* src); // 0x82333BB8
int String_CompareNoCase(const char* a, const char* b);                 // 0x821B2C58
int String_Printf(char* dest, size_t size, const char* format, ...);    // 0x82333C18
char* String_AppendInt(char* dest, size_t size, int32_t value);         // 0x82333D20, in decimal
// The Xbox takes decimals in r6 and leaves r5 unused.
void String_AppendTimeMinSec(char* dest, size_t size, float seconds, int32_t decimals); // 0x82333E88
int String_FormatMsAsHMS(char* dest, uint32_t ms);                            // 0x823340E8
int WString_Printf(char16_t* dest, size_t size, const char16_t* format, ...); // 0x82334150
int32_t WString_ParseInt(const char16_t* text);                              // as _wtoi
char16_t* String_AsciiToWide(char16_t* dest, const char* src, uint32_t count); // 0x823341D0
uint32_t WString_ToAscii(char* dest, const char16_t* src, uint32_t count);     // 0x82334238, the text's length
uint32_t String_HashElfLowercase(const char* text);                          // 0x82A03C20
