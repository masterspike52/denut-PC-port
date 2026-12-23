#ifndef DENUT_WATER_COMMON_HLSLI
#define DENUT_WATER_COMMON_HLSLI

// For the water's shaders of both stages, after vertex.hlsli or pixel.hlsli.

// pow, but 0 to the power of 0 is 1.
float Power(float base, float exponent)
{
    return exponent == 0.0 ? 1.0 : pow(abs(base), exponent);
}

// The normal that two components from 0 to 1 stand for, with y up. It's not quite of length 1.
float3 UnpackNormal(float2 packed)
{
    const float2 sides = packed * 2.0 - 1.0;
    return float3(sides.x, sqrt(abs(1.0 - dot(sides, sides))), sides.y);
}

#endif
