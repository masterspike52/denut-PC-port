#include "core/string_util.h"

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>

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
    const int result = std::vsnprintf(dest, size, format, args);
    va_end(args);
    return result >= 0 && static_cast<size_t>(result) < size ? result : -1;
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

namespace
{
// Writes what fits into dest, always leaving room for the end.
class WideOutput
{
public:
    WideOutput(char16_t* dest, size_t size) : dest_(dest), room_(size - 1) {}

    void Put(char16_t c)
    {
        if (length_ < room_)
            dest_[length_++] = c;
    }

    // The first length characters, padded to width.
    template <typename Char>
    void PutText(const Char* text, size_t length, size_t width, bool left)
    {
        const size_t padding = width > length ? width - length : 0;
        for (size_t i = 0; !left && i < padding; ++i)
            Put(u' ');
        for (size_t i = 0; i < length; ++i)
            Put(static_cast<char16_t>(static_cast<std::make_unsigned_t<Char>>(text[i])));
        for (size_t i = 0; left && i < padding; ++i)
            Put(u' ');
    }

    int Finish()
    {
        dest_[length_] = u'\0';
        return static_cast<int>(length_);
    }

private:
    char16_t* dest_;
    size_t room_;
    size_t length_ = 0;
};

template <typename Char>
size_t LengthUpTo(const Char* text, size_t limit)
{
    size_t length = 0;
    while (length < limit && text[length])
        ++length;
    return length;
}

enum class ArgumentSize
{
    Normal,
    Half,
    Long,
    LongLong,
};
} // namespace

// 0x82334150. Truncates to fit; "%s" and "%ls" take a wide string, "%S" and "%hs" a narrow one, as in the Xbox's.
int WString_Printf(char16_t* dest, size_t size, const char16_t* format, ...)
{
    WideOutput out(dest, size);
    va_list args;
    va_start(args, format);
    while (*format)
    {
        if (*format != u'%')
        {
            out.Put(*format++);
            continue;
        }
        ++format;

        // The same conversion for the narrow printf, which writes the numbers.
        char narrow[32] = "%";
        size_t used = 1;
        bool left = false;
        for (; *format && WString_FindChar(const_cast<char16_t*>(u"-+ #0"), *format); ++format)
        {
            left |= *format == u'-';
            if (used < 6)
                narrow[used++] = static_cast<char>(*format);
        }
        const auto readNumber = [&](int32_t& value) {
            value = 0;
            for (; *format >= u'0' && *format <= u'9'; ++format)
                value = value * 10 + (*format - u'0');
        };
        int32_t width = 0;
        if (*format == u'*')
        {
            width = va_arg(args, int);
            ++format;
        }
        else
        {
            readNumber(width);
        }
        if (width < 0)
        {
            left = true;
            narrow[used++] = '-';
            width = -width;
        }
        int32_t precision = -1;
        if (*format == u'.')
        {
            ++format;
            if (*format == u'*')
            {
                precision = va_arg(args, int);
                ++format;
            }
            else
            {
                readNumber(precision);
            }
        }
        ArgumentSize argumentSize = ArgumentSize::Normal;
        for (;; ++format)
        {
            if (*format == u'h')
                argumentSize = ArgumentSize::Half;
            else if (*format == u'l' || *format == u'w')
                argumentSize = argumentSize == ArgumentSize::Long ? ArgumentSize::LongLong : ArgumentSize::Long;
            else
                break;
        }
        if (!*format)
            break;

        const char16_t conversion = *format++;
        const size_t limit = precision < 0 ? SIZE_MAX : static_cast<size_t>(precision);
        // Without a width and precision, "%*.*d" writes as "%d".
        char number[512];
        const auto putNumber = [&](const char* type, auto value) {
            std::memcpy(narrow + used, "*.*", 3);
            std::memcpy(narrow + used + 3, type, std::strlen(type) + 1);
            std::snprintf(number, sizeof(number), narrow, width, precision, value);
            out.PutText(number, std::strlen(number), 0, false);
        };
        switch (conversion)
        {
        case u's':
        case u'S':
        {
            const bool isNarrow = argumentSize == ArgumentSize::Half ||
                                  (conversion == u'S' && argumentSize == ArgumentSize::Normal);
            if (isNarrow)
            {
                const char* text = va_arg(args, const char*);
                text = text ? text : "(null)";
                out.PutText(text, LengthUpTo(text, limit), static_cast<size_t>(width), left);
            }
            else
            {
                const char16_t* text = va_arg(args, const char16_t*);
                text = text ? text : u"(null)";
                out.PutText(text, LengthUpTo(text, limit), static_cast<size_t>(width), left);
            }
            break;
        }
        case u'c':
        case u'C':
        {
            const auto character = static_cast<char16_t>(va_arg(args, int));
            out.PutText(&character, 1, static_cast<size_t>(width), left);
            break;
        }
        case u'd':
        case u'i':
            if (argumentSize == ArgumentSize::LongLong)
                putNumber("lld", va_arg(args, long long));
            else if (argumentSize == ArgumentSize::Half)
                putNumber("d", static_cast<int>(static_cast<int16_t>(va_arg(args, int))));
            else
                putNumber("d", va_arg(args, int));
            break;
        case u'u':
        case u'x':
        case u'X':
        case u'o':
        {
            const char type[] = {static_cast<char>(conversion), '\0'};
            const char longType[] = {'l', 'l', static_cast<char>(conversion), '\0'};
            if (argumentSize == ArgumentSize::LongLong)
                putNumber(longType, va_arg(args, unsigned long long));
            else if (argumentSize == ArgumentSize::Half)
                putNumber(type, static_cast<unsigned>(static_cast<uint16_t>(va_arg(args, unsigned))));
            else
                putNumber(type, va_arg(args, unsigned));
            break;
        }
        case u'f':
        case u'e':
        case u'E':
        case u'g':
        case u'G':
        {
            const char type[] = {static_cast<char>(conversion), '\0'};
            putNumber(type, va_arg(args, double));
            break;
        }
        default: // "%%", and anything else as it stands
            out.Put(conversion);
            break;
        }
    }
    va_end(args);
    return out.Finish();
}

int32_t WString_ParseInt(const char16_t* text)
{
    while (*text == u' ' || (*text >= u'\t' && *text <= u'\r'))
        ++text;
    const bool negative = *text == u'-';
    if (negative || *text == u'+')
        ++text;
    int64_t value = 0;
    for (; *text >= u'0' && *text <= u'9' && value <= INT32_MAX; ++text)
        value = value * 10 + (*text - u'0');
    value = negative ? -value : value;
    return static_cast<int32_t>(value > INT32_MAX ? INT32_MAX : value < INT32_MIN ? INT32_MIN : value);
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
