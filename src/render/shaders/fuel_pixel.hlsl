#include "effects_pixel.hlsli"

// The fuel in a vehicle's tank, up to where it's filled and with the scene's shadows on it.

static const uint kShadowRow = 188; // from the world to the shadow map
static const uint kTaps = 8;
static const int2 kTapPlaces[kTaps] = {int2(0, 0),  int2(1, 0),  int2(0, 1),  int2(1, 1),
                                       int2(-1, 0), int2(-1, 1), int2(0, -1), int2(1, -1)};

static float fillHeight = c[192].x;
static float4 fuelColour = c[193];

Texture2D<float4> shadowMap : register(t16);
SamplerState shadowMapSampler_point_t16 : register(s0);

// The shadow takes half of the light where all of the texels around have something nearer to the light.
float LightAt(float3 inWorld)
{
    const float4x4 toMap = float4x4(c[kShadowRow], c[kShadowRow + 1], c[kShadowRow + 2], c[kShadowRow + 3]);
    const float4 inMap = mul(toMap, float4(inWorld, 1.0));
    const float2 place = float2(inMap.w + inMap.x, inMap.w - inMap.y) * 0.5;

    float light = 1.0;
    [unroll]
    for (uint i = 0; i < kTaps; ++i)
    {
        const float lit = Arranged(shadowMap.Sample(shadowMapSampler_point_t16, place, kTapPlaces[i]), 16).x;
        if (inMap.z > lit)
            light -= 0.5 / kTaps;
    }
    return light;
}

float4 Fuel(PixelInput input) : SV_Target0
{
    const float3 inWorld = input.texcoord0.xyz;
    const float light = LightAt(inWorld);
    if (inWorld.y >= fillHeight)
        discard;
    return Tested(float4(fuelColour.xyz * light, fuelColour.w));
}
