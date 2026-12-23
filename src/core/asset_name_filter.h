#pragma once

#include <cstdint>

// Matches '_'-separated parts of an asset name; a null token matches any part.
struct AssetNameFilter
{
    int32_t count;
    const char* tokens[1]; // count entries
};

// Case-folded glob compare; 0 on a match.
int32_t AssetNameFilter_Matches_helper(const char* text, const char* pattern, uint32_t textLength,
                                       uint32_t patternLength, char wildcard); // 0x82333908
const char* String_FindLastNoCase(const char* text, const char* sub);          // 0x82333C68
bool AssetNameFilter_Matches(const char* name, int32_t count, const char* const* tokens); // 0x8228E908
