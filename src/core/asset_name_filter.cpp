#include "core/asset_name_filter.h"

#include <cstring>

namespace
{
// Inlined compare: case folds by clearing bit 5, and stops at a NUL in the first string.
int32_t CompareFolded(const char* a, const char* b, uint32_t count)
{
    for (; count; --count)
    {
        const int32_t x = static_cast<uint8_t>(*a++) & 0xDF;
        const int32_t y = static_cast<uint8_t>(*b++) & 0xDF;
        if (x != y)
            return x - y;
        if (!x)
            return 0;
    }
    return 0;
}
} // namespace

// 0x82333C68
const char* String_FindLastNoCase(const char* text, const char* sub)
{
    const int32_t textLength = static_cast<int32_t>(std::strlen(text));
    const int32_t subLength = static_cast<int32_t>(std::strlen(sub));
    for (int32_t offset = textLength - subLength; offset >= 0; --offset)
    {
        if (!CompareFolded(text + offset, sub, subLength))
            return text + offset;
    }
    return nullptr;
}

// 0x82333908. Splits the pattern at its first wildcard and anchors the rest at its last match.
int32_t AssetNameFilter_Matches_helper(const char* text, const char* pattern, uint32_t textLength,
                                       uint32_t patternLength, char wildcard)
{
    const char* star = std::strchr(pattern, wildcard);
    const uint32_t starOffset = static_cast<uint32_t>(star - pattern);

    if ((patternLength <= 1 || textLength <= 1) && !CompareFolded(pattern, &wildcard, 1))
        return 0;

    if (!star || starOffset >= patternLength)
    {
        if (textLength != patternLength)
            return -1;
        return CompareFolded(text, pattern, textLength);
    }

    if (starOffset < patternLength - 1)
    {
        const char* rest = star + 1;
        const char* found = String_FindLastNoCase(text, rest);
        if (!found)
            return -1;
        const uint32_t foundOffset = static_cast<uint32_t>(found - text);
        const int32_t head = AssetNameFilter_Matches_helper(text, pattern, foundOffset, starOffset + 1, wildcard);
        return AssetNameFilter_Matches_helper(found, rest, textLength - foundOffset,
                                              static_cast<uint32_t>(std::strlen(rest)), wildcard) +
               head;
    }

    // The wildcard ends the pattern.
    const int32_t head = AssetNameFilter_Matches_helper(text, pattern, starOffset, starOffset, wildcard);
    const char* tail = text + starOffset;
    return AssetNameFilter_Matches_helper(tail, star, static_cast<uint32_t>(std::strlen(tail)), 1, wildcard) +
           head;
}

// 0x8228E908. Token i is matched against part i of the name; part 1 must also have the token's length.
bool AssetNameFilter_Matches(const char* name, int32_t count, const char* const* tokens)
{
    for (int32_t index = 0; index < count; ++index)
    {
        const char* token = tokens[index];
        if (!token)
            continue;

        const char* part = "";
        uint32_t partLength = 0;
        int32_t partNumber = 1;
        for (const char* c = name;; ++c)
        {
            const char* start = c;
            while (*c && *c != '_')
                ++c;
            if (partNumber == index + 1)
            {
                part = start;
                partLength = static_cast<uint32_t>(c - start);
                break;
            }
            if (!*c)
                break;
            ++partNumber;
        }

        if (!partLength)
            return false;
        const uint32_t tokenLength = static_cast<uint32_t>(std::strlen(token));
        if (index == 1 && partLength != tokenLength)
            return false;
        if (AssetNameFilter_Matches_helper(part, token, partLength, tokenLength, '*'))
            return false;
    }
    return true;
}
