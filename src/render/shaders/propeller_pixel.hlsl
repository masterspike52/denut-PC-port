#include "effects_pixel.hlsli"

// The scene behind a propeller, blurred along the circles that its blades go round in.

static const uint kSteps = 6; // the pixel's own place and five further round
static const float kStepAngle = kPi / 20.0;

static float4 screenRowX = c[192]; // from the propeller's own space
static float4 screenRowY = c[193];
static float4 screenRowW = c[195];
static float direction = c[196].y;
static float weights[kSteps] = {c[197].x, c[197].y, c[197].z, c[197].w, c[196].z, c[196].w};

Texture2D<float4> scene : register(t0);
SamplerState sceneSampler_linear : register(s0);

float3 SceneBehind(float2 place)
{
    const float3 inPlane = float3(place, 1.0);
    const float2 onScreen = float2(dot(inPlane, screenRowX.xyw), dot(inPlane, screenRowY.xyw));
    const float2 there = TextureCoordinates(onScreen / dot(inPlane, screenRowW.xyw));
    return TexelAt(scene, sceneSampler_linear, 0, there).xyz;
}

float4 PropellerBlur(PixelInput input) : SV_Target0
{
    const float2 place = OnScreen(input.texcoord0.xy);
    if (dot(place, place) > 1.0)
        discard;

    const float2 round = float2(-place.y, place.x) * direction;
    float3 sum = 0.0;
    [unroll]
    for (uint i = 0; i < kSteps; ++i)
        sum += SceneBehind(place * cos(i * kStepAngle) + round * sin(i * kStepAngle)) * weights[i];
    return Tested(float4(sum, 1.0));
}
