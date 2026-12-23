#include "core/string_util.h"

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>

// 0x821B2C58. Letters fold by clearing bit 5 of every character above a space.
int String_CompareNoCase(const char* a, const char* b)
{
    for (;; ++a, ++b)
    {
        uint8_t ca = static_cast<uint8_t>(*a);
        uint8_t cb = static_cast<uint8_t>(*b);
        if (ca > 0x20)
            ca &= 0xDF;
        if (cb > 0x20)
            cb &= 0xDF;
        if (ca != cb)
            return ca - cb;
        if (!ca)
            return 0;
    }
}

// 0x82333BB8
char* String_AppendTruncated(char* dest, size_t size, const char* src)
{
    char* const end = dest + size;
    char* out = dest;
    while (*out)
        ++out;

    while (out < end)
    {
        const char c = *src++;
        *out++ = c;
        if (!c)
            break;
    }
    if (out == end)
        out[-1] = '\0';
    return dest;
}

// 0x82333C18
int String_Printf(char* dest, size_t size, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    const int result = vsnprintf_s(dest, size, size - 1, format, args);
    va_end(args);
    return result;
}

// 0x82333D20. Each character goes on only while it and the terminator fit.
char* String_AppendInt(char* dest, size_t size, int32_t value)
{
    auto append = [&](char c) {
        const size_t length = std::strlen(dest);
        if (length + 1 < size)
        {
            dest[length] = c;
            dest[length + 1] = '\0';
        }
    };
    if (value == 0)
    {
        append('0');
        return dest;
    }
    if (value < 0)
    {
        append('-');
        value = -value;
    }
    char digits[16] = {};
    int32_t count = 0;
    while (value)
    {
        const size_t length = std::strlen(digits);
        if (length + 1 < sizeof(digits))
        {
            digits[length] = static_cast<char>('0' + value % 10);
            digits[length + 1] = '\0';
        }
        value /= 10;
        ++count;
    }
    for (int32_t i = count; i > 0; --i)
        append(digits[i - 1]);
    return dest;
}

// 0x82333E88. Appends the time as mm:ss, minutes capped at 99 (with 59 seconds), then decimals digits of the
// fraction. The Xbox floors by rounding x - 0.49999999 to nearest.
void String_AppendTimeMinSec(char* dest, size_t size, float seconds, int32_t decimals)
{
    constexpr double kFloorBias = 0x1.FFFFFF543388Fp-2; // dbl_82109918
    constexpr float kMaxMinutes = 99.0f;                // flt_82109B3C
    const float minutes = seconds * (1.0f / 60.0f);     // flt_82109914
    const auto whole = static_cast<float>(std::nearbyint(static_cast<double>(seconds) - kFloorBias));
    const float fraction = seconds - whole;
    const int32_t shownMinutes = static_cast<int32_t>(minutes - kMaxMinutes >= 0.0f ? kMaxMinutes : minutes);
    const auto wholeMinutes = static_cast<float>(std::nearbyint(static_cast<double>(minutes) - kFloorBias));
    int32_t shownSeconds =
        static_cast<int32_t>(static_cast<float>((static_cast<double>(minutes) - wholeMinutes) * 60.0));
    if (minutes > kMaxMinutes)
        shownSeconds = 59;

    char part[64];
    String_Printf(part, sizeof(part), shownMinutes >= 10 ? "%d:" : "0%d:", shownMinutes);
    String_AppendTruncated(dest, size, part);
    String_Printf(part, sizeof(part), shownSeconds >= 10 ? "%d" : "0%d", shownSeconds);
    String_AppendTruncated(dest, size, part);
    if (!decimals)
        return;

    String_AppendTruncated(dest, size, ".");
    int32_t scale = 1;
    for (int32_t i = 0; i < decimals; ++i)
        scale *= 10;
    const auto digits = static_cast<uint32_t>(static_cast<int64_t>(
        static_cast<float>(std::nearbyint(static_cast<float>(scale) * fraction))));
    for (int32_t place = decimals - 1; place > 0; --place)
    {
        uint32_t limit = 1;
        for (int32_t i = 0; i < place; ++i)
            limit *= 10;
        if (digits < limit)
            String_AppendTruncated(dest, size, "0");
    }
    String_Printf(part, sizeof(part), "%d", static_cast<int32_t>(digits));
    String_AppendTruncated(dest, size, part);
}

// 0x82A03C20. The ELF hash of the text with ASCII capitals lowered; bytes from 0x80 count as negative.
uint32_t String_HashElfLowercase(const char* text)
{
    uint32_t hash = 0;
    for (;; ++text)
    {
        int32_t c = static_cast<signed char>(*text);
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
        if (!c)
            break;
        hash = hash * 16 + static_cast<uint32_t>(c);
        if (const uint32_t high = hash & 0xF0000000)
            hash ^= (high >> 24) | high;
    }
    return hash;
}

// 0x823340E8. Milliseconds as hours, minutes and seconds into a 256-byte buffer.
int String_FormatMsAsHMS(char* dest, uint32_t ms)
{
    const uint32_t hours = ms / 3600000;
    const uint32_t rest = ms - hours * 3600000;
    const uint16_t minutes = static_cast<uint16_t>(rest / 60000);
    const uint16_t seconds = static_cast<uint16_t>((rest - minutes * 60000u) / 1000);
    return String_Printf(dest, 256, "%d:%02d:%02d", hours, minutes, seconds);
}

// 0x82334150. Truncates to fit; "%S" takes a narrow string, as in the Xbox's wide printf.
int WString_Printf(char16_t* dest, size_t size, const char16_t* format, ...)
{
    va_list args;
    va_start(args, format);
    int result = _vsnwprintf_s(reinterpret_cast<wchar_t*>(dest), size, _TRUNCATE,
                               reinterpret_cast<const wchar_t*>(format), args);
    va_end(args);
    if (result == -1)
    {
        dest[size - 1] = 0;
        result = static_cast<int>(size - 1);
    }
    return result;
}

// 0x823341D0. Widens at most count characters; the terminator is only written when the text is shorter.
char16_t* String_AsciiToWide(char16_t* dest, const char* src, uint32_t count)
{
    const uint32_t length = static_cast<uint32_t>(std::strlen(src));
    for (uint32_t i = 0; i < length && i < count; ++i)
        dest[i] = static_cast<char16_t>(static_cast<unsigned char>(src[i]));
    if (length < count)
        dest[length] = 0;
    return dest;
}

// 0x82334238. Keeps each character's low byte; the end is written only when the text is shorter than count.
uint32_t WString_ToAscii(char* dest, const char16_t* src, uint32_t count)
{
    const auto length = static_cast<uint32_t>(WString_Length(src));
    for (uint32_t i = 0; i < length && i < count; ++i)
        dest[i] = static_cast<char>(src[i]);
    if (length < count)
        dest[length] = '\0';
    return length;
}
