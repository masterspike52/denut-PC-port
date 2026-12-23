#include "pixel.hlsli"
#include "water_common.hlsli"

// The shore line: how high the ground is wet, the light that the waves gather, and both put on the scene.

static const float kCausticStrength = 8000.0;
static const float kFloodedWetness = 0.02; // how much higher than the water the ground gets wet

// The wet map.
static float dryingOffset = c[192].x; // what a frame takes off
static float wetScale = c[192].y;
static float wetToMap = c[192].z;
static float2 mapMovement = c[193].xy;

// The composite.
static float4 depthRange = c[192];
static float2 viewSize = c[193].xy; // at a distance of 1
static float2 heightToWorld = c[193].zw;
static float4 mapArea = c[197]; // the corner and 1 / the size
static float3 halfLight = c[198].xyz;
static float3 highlightColour = c[199].xyz;

Texture2D<float4> sceneDepth : register(t0);
Texture2D<float4> wetHeights : register(t1);
Texture2D<float4> waterHeights : register(t2);
Texture2D<float4> caustics : register(t3);
SamplerState depthSampler_point : register(s0);
SamplerState wetSampler_linear : register(s1);
SamplerState wetPointSampler_point : register(s1);
SamplerState waterSampler_linear : register(s2);
SamplerState waterPointSampler_point : register(s2);
SamplerState causticSampler_linear : register(s3);

float2 HalfTexel(Texture2D<float4> of)
{
    float2 size;
    of.GetDimensions(size.x, size.y);
    return 0.5 / size;
}

// The highest of the water now and of what was wet a frame ago, which dries.
float4 WetMap(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float2 before = place + mapMovement;
    const float water =
        Arranged(waterHeights.Sample(waterPointSampler_point, place + HalfTexel(waterHeights)), 2).x * wetScale;
    const float wet =
        Arranged(wetHeights.Sample(wetPointSampler_point, before + HalfTexel(wetHeights)), 1).x * wetScale;
    const float highest = max(water + kFloodedWetness, wet + dryingOffset);
    return Tested(float4(saturate(highest * wetToMap), 0.0, 0.0, 1.0));
}

// Light gathers where the water's height changes.
float4 Caustics(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float change = Arranged(waterHeights.Sample(waterSampler_linear, place), 2).x -
                         Arranged(waterHeights.Sample(waterSampler_linear, place, int2(1, 1)), 2).x;
    return Tested(float4(abs(change).xxx * kCausticStrength, 1.0));
}

// The places are around the texel at (1, 1).
float4 BlurCaustics(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float middle = Arranged(caustics.Sample(causticSampler_linear, place, int2(1, 1)), 3).x;
    const float corners = Arranged(caustics.Sample(causticSampler_linear, place), 3).x +
                          Arranged(caustics.Sample(causticSampler_linear, place, int2(2, 0)), 3).x +
                          Arranged(caustics.Sample(causticSampler_linear, place, int2(0, 2)), 3).x +
                          Arranged(caustics.Sample(causticSampler_linear, place, int2(2, 2)), 3).x;
    const float sides = Arranged(caustics.Sample(causticSampler_linear, place, int2(-1, 1)), 3).x +
                        Arranged(caustics.Sample(causticSampler_linear, place, int2(3, 1)), 3).x +
                        Arranged(caustics.Sample(causticSampler_linear, place, int2(1, -1)), 3).x +
                        Arranged(caustics.Sample(causticSampler_linear, place, int2(1, 3)), 3).x;
    return Tested(float4(saturate(middle + corners * 0.16 + sides * 0.09).xxx, 1.0));
}

float4 Composite(PixelInput input) : SV_Target0
{
    const float2 own = input.texcoord0.xy;
    const float depth = 1.0 - Arranged(sceneDepth.Sample(depthSampler_point, own + HalfTexel(sceneDepth)), 0).x;
    const float z = (depth * depthRange.w + depthRange.y) / (depth * depthRange.z + depthRange.x);
    const float away = depthRange.w - z * depthRange.z;
    const float4 inView = float4(input.texcoord0.zw * viewSize * away, z, 1.0);
    const float3 world = float3(dot(inView, c[194]), dot(inView, c[195]), dot(inView, c[196]));
    const float3 eye = float3(c[194].w, c[195].w, c[196].w);
    const float2 place = (world.xz - mapArea.xy) * mapArea.zw;

    const float wetAbove =
        Arranged(wetHeights.Sample(wetSampler_linear, place), 1).x * heightToWorld.x + heightToWorld.y - world.y;
    const float waterAbove =
        Arranged(waterHeights.Sample(waterSampler_linear, place), 2).x * heightToWorld.x + heightToWorld.y - world.y;
    const float caustic = Arranged(caustics.Sample(causticSampler_linear, place), 3).x;
    if (any(world.xz < mapArea.xy) || any(place > 1.0) || wetAbove <= 0.0)
        return Tested(0.0);

    const float2 fromEdges = 1.0 - abs(place * 2.0 - 1.0);
    const float edgeFade = saturate(fromEdges.x * fromEdges.y * 2.0);
    const float3 toEye = eye - world;
    const float3 between = normalize(normalize(toEye) * 0.5 + halfLight);
    const float highlight = pow(saturate(between.y), 10.0) * saturate(1.0 - waterAbove); // the ground's normal is up
    const float gathered = caustic * saturate(waterAbove * 0.15);
    const float opacity = saturate(wetAbove * 6.0 / length(toEye) * 50.0) * edgeFade * saturate(0.3 + gathered * 0.3);
    return Tested(float4(highlightColour * highlight + gathered * 0.6, opacity));
}
