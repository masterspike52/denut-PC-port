#include "effects_pixel.hlsli"
#include "samples.hlsli"

// Footprints, whose depth is made by going along the look into a texture with heights. The ground there gets shifted.

static const uint kMostSteps = 32;
static const uint kGroundBit = 2; // of the stencil, on what footprints may be
static const float3 kToLight = float3(2.0, 2.0, 1.0) / 3.0;

static float3 eye = c[199].xyz;
static float4 screenRowX = c[200];
static float4 screenRowY = c[201];
static float4 screenRowW = c[203];
static float2 inverseSize = c[204].xy; // of the quad
static float2 quadSize = c[205].yz;
static float4 viewportShare = c[206]; // of the screen: its size and corner

Texture2D<float4> normals : register(t1);
SamplerState normalsSampler_linear : register(s1);
Texture2D<float4> heights : register(t2); // the height, and the alpha in z
SamplerState heightsSampler : register(s2);
SamplerState heightsSampler_linear_t2 : register(s4);
Texture2D<float4> scene : register(t3);
SamplerState sceneSampler_linear : register(s3);
Texture2D<float4> stencil : register(t5);
SamplerState stencilSampler_point : register(s5);
Texture2DMS<float4> sampledScene : register(t3); // these for what's read before it's copied to the textures
Texture2DMS<uint2> sampledStencil : register(t5);

struct Quad
{
    float3 along;
    float3 across;
    float3 up;
};

// Fewer steps where the texture is far away.
float StepsAt(float2 place)
{
    const float level = max(heights.CalculateLevelOfDetailUnclamped(heightsSampler, place), 0.0);
    return floor(30.0 / (1.0 + 0.5 * level)) + 2.0;
}

// Goes from the quad down into the texture until it's below the heights, and returns the place where it meets them.
float2 PlaceBelow(float2 place, float3 step, float steps)
{
    float2 there = place;
    float2 lastPlace = place;
    float height = Arranged(heights.Sample(heightsSampler_linear_t2, place), 2).x;
    float lastHeight = height;
    float ray = 1.0;
    float lastRay = 1.0;
    const bool isLow = height < 1.0;
    bool goesOn = isLow;
    [unroll]
    for (uint i = 0; i < kMostSteps; ++i)
    {
        if (goesOn)
        {
            lastPlace = there;
            lastHeight = height;
            there = saturate(there + step.xy);
        }
        const float2 right = ddx(there);
        const float2 down = ddy(there);
        if (goesOn)
        {
            height = Arranged(heights.SampleGrad(heightsSampler_linear_t2, there, right, down), 2).x;
            lastRay = ray;
            ray += step.z;
            const bool isWithin = all(there > 0.0) && all(there < 1.0) && float(i + 1) < steps;
            goesOn = ray > height && (i == 0 || isWithin);
        }
    }

    float share = (lastHeight - lastRay) / ((ray - lastRay) - (height - lastHeight));
    if (share < 0.0)
        share = 1.0;
    return isLow ? saturate(lastPlace + step.xy * saturate(share)) : place;
}

float2 PlaceOnScreen(float3 position)
{
    const float4 whole = float4(position, 1.0);
    const float2 onScreen = float2(dot(whole, screenRowX), dot(whole, screenRowY)) / dot(whole, screenRowW);
    return TextureCoordinates(onScreen) * viewportShare.xy + viewportShare.zw;
}

bool IsGround(float2 onScreen, float2 texelsAway, bool ofSamples)
{
    if (ofSamples)
        return (StencilAt(sampledStencil, onScreen, texelsAway) & kGroundBit) != 0;
    const float2 place = onScreen + (texelsAway + 0.5) / SizeOf(stencil);
    return HasBit(Arranged(stencil.Sample(stencilSampler_point, place), 5).z, float(kGroundBit));
}

float3 SceneAt(float2 onScreen, bool ofSamples)
{
    if (ofSamples)
        return SmoothAverageAt(sampledScene, onScreen).xyz;
    return TexelAt(scene, sceneSampler_linear, 3, onScreen).xyz;
}

// The ground at the shifted place, or what's at the pixel itself where there's no ground, or both at its edges.
float3 GroundBelow(float3 position, float3 shifted, bool ofSamples)
{
    const float2 here = PlaceOnScreen(position);
    const float2 there = PlaceOnScreen(shifted);
    const float3 own = SceneAt(here, ofSamples);
    const float3 below = SceneAt(there, ofSamples);
    const bool usesOwn = !IsGround(there, float2(0.0, -2.0), ofSamples);
    const bool usesBelow = IsGround(there, float2(0.0, -1.0), ofSamples);

    const float3 sum = (usesOwn ? own : 0.0) + (usesBelow ? below : 0.0);
    return usesOwn && usesBelow ? sum * 0.5 : sum;
}

float4 Print(PixelInput input, bool ofSamples)
{
    const float3 position = input.texcoord0.xyz;
    const float fade = input.texcoord0.w;
    const float2 place = float2(input.tangent0.w, input.binormal0.w);

    Quad quad;
    quad.along = normalize(input.tangent0.xyz);
    quad.across = normalize(input.binormal0.xyz);
    quad.up = normalize(input.normal0.xyz);

    const float3 look = normalize(position - eye);
    const float steps = StepsAt(place);
    float3 step;
    step.xy = float2(dot(look, quad.along), -dot(look, quad.across)) * inverseSize;
    step.z = dot(look, quad.up) * input.normal0.w;
    step /= steps * length(step.xy);

    const float2 below = PlaceBelow(place, step, steps);
    const float2 moved = (below - place) * quadSize;
    const float3 ground = GroundBelow(position, position + quad.along * moved.x - quad.across * moved.y, ofSamples);

    const float3 packed = Arranged(normals.Sample(normalsSampler_linear, below), 1).xyz;
    const float3 normal = mul(normalize(packed * 2.0 - 1.0), float3x3(quad.along, quad.across, quad.up));
    const float4 heightAndAlpha = Arranged(heights.Sample(heightsSampler_linear_t2, below), 2);
    const float light = saturate(saturate(0.25 + 0.75 * heightAndAlpha.x) + saturate(dot(normal, kToLight)));
    return Tested(float4(ground * lerp(1.0, light, fade), heightAndAlpha.z));
}

float4 FootPrint(PixelInput input) : SV_Target0
{
    return Print(input, false);
}

float4 FootPrintOfSamples(PixelInput input) : SV_Target0
{
    return Print(input, true);
}
