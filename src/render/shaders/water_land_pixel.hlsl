#include "water_view.hlsli"

// The land under and beside the simulated water, with the light that the water's waves gather on it.

static const float kIndexRatio = 0.75; // of air to water

static float3 light = c[32].xyz;
static float3 lightColour = c[33].xyz;
static float3 lightThroughWater = c[34].xyz;

Texture2DArray<float4> layers : register(t0);
Texture2D<float4> ground : register(t1);
Texture2D<float4> shadows : register(t2);
SamplerState layerSampler_volumelinear : register(s0);
SamplerState groundSampler : register(s1);
SamplerState shadowSampler : register(s2);

// The ground itself, and more of the layers the higher it has been piled up.
float3 GroundColour(PixelInput input)
{
    const float3 piled = SampleStack(layers, layerSampler_volumelinear, input.texcoord0.xyz, 0).xyz;
    const float3 own = Arranged(ground.Sample(groundSampler, input.texcoord0.xy), 1).xyz;
    return lerp(own, piled, input.texcoord0.w);
}

// The more the water's surface bends the light towards here, the brighter; a little less than usual elsewhere.
float GatheredLight(float3 waterNormal)
{
    const float facing = dot(waterNormal, lightThroughWater);
    const float straight = abs(facing);
    const float bent = sqrt(abs(1.0 - kIndexRatio * kIndexRatio * (1.0 - straight * facing))) - kIndexRatio * straight;
    const float towards = saturate(dot(kIndexRatio * lightThroughWater + bent * waterNormal, light));
    const float gathered = towards * towards * towards * towards - 0.2;
    return gathered + max(gathered * 2.0, 0.0);
}

float4 LandUnderWater(PixelInput input) : SV_Target0
{
    const float shadow = Arranged(shadows.Sample(shadowSampler, input.texcoord2.xy), 2).x == 1.0 ? 1.0 : 0.5;
    const float direct = saturate(dot(Normalized(input.texcoord1.xyz), light) * 0.5 + 0.4);
    const float gathered = GatheredLight(Normalized(input.texcoord3.xyz)) * saturate(input.texcoord3.w);
    return Tested(float4(GroundColour(input) * lightColour * (direct + gathered) * shadow, 1.0));
}

float4 LandWithoutWater(PixelInput input) : SV_Target0
{
    const float direct = saturate(dot(Normalized(input.texcoord1.xyz), light) * 0.75 + 0.25);
    return Tested(float4(GroundColour(input) * lightColour * direct, 1.0));
}
