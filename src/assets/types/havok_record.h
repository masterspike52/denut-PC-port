#pragma once

#include <cstdint>

#include "assets/codec.h"

namespace assets
{
constexpr uint32_t kHavokRecordBytes = 32; // HavokAsset, padded

// A havok asset's record but for what its converter and its loader handle themselves: the descriptions of its objects
// with their sizes, and a mesh's vertices and indices. The built record has nulls and zeros in their place.
void VisitHavok(Codec& c, uint32_t at);
} // namespace assets
