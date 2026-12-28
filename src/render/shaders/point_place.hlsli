#ifndef DENUT_POINT_PLACE_HLSLI
#define DENUT_POINT_PLACE_HLSLI

#include "pixel.hlsli"

// Where in the point a pixel is, from 0 to 1 across and down, as vertex.hlsli's PlaceCorner gave it.
float2 PointPlace(PixelInput input)
{
    return input.binormal0.xy;
}

#endif
