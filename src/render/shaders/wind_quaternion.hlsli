#ifndef DENUT_WIND_QUATERNION_HLSLI
#define DENUT_WIND_QUATERNION_HLSLI

// For the wind's vertex shaders. Quaternions have their real part last.

float4 Product(float4 a, float4 b)
{
    return float4(a.w * b.xyz + b.w * a.xyz + cross(a.xyz, b.xyz), a.w * b.w - dot(a.xyz, b.xyz));
}

float4 Conjugate(float4 rotation)
{
    return float4(-rotation.xyz, rotation.w);
}

#endif
