#pragma once

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>
#include <system_error>

// std::from_chars for a float in decimal, which Macs only have from macOS 26 on.
inline std::from_chars_result Float_FromChars(const char* first, const char* last, float* out)
{
#if defined(__APPLE__)
    const std::string_view text(first, static_cast<size_t>(last - first));
    const std::string number(text.substr(0, text.find_first_not_of("0123456789+-.eE")));
    if (number.starts_with('+'))
        return {first, std::errc::invalid_argument};
    char* end = nullptr;
    const float value = std::strtof(number.c_str(), &end);
    if (end == number.c_str())
        return {first, std::errc::invalid_argument};
    const char* const stop = first + (end - number.c_str());
    // As with from_chars, a number that's too large or too close to zero leaves out as it was.
    const bool isZero = number.substr(0, number.find_first_of("eE")).find_first_of("123456789") == std::string::npos;
    if (std::isinf(value) || (value == 0.0f && !isZero))
        return {stop, std::errc::result_out_of_range};
    *out = value;
    return {stop, std::errc()};
#else
    return std::from_chars(first, last, *out);
#endif
}
