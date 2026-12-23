#include "water_view.hlsli"

// Simulated water that is drawn from a texture of its normals, and liquid with a texture smeared along its flow.

static const float3 kFogColour = float3(0.1, 0.12, 0.15);
static const float kShift = 0.1;
static const uint kSmearSteps = 8;
static const float kSmearRepeat = 32.0;
static const float kLiquidOpacity = 0.3; // where it has no depth
static const float kLiquidOpacityPerDepth = 0.00075;

static float3 light = c[32].xyz;
static float3 lightColour = c[33].xyz;

// Water.
static float4 depthToView = c[37]; // the view's size at a distance of 1, then the depth's range
static float3 upInView = c[68].xyz;

// Liquid.
static float3 rightInWorld = c[34].xyz;
static float3 upInWorld = c[35].xyz;
static float smearStep = c[36].x;
static float2 liquidDepthRange = c[37].xy;

Texture2D<float4> normals : register(t0);
Texture2D<float4> mirrored : register(t1);
Texture2D<float4> depthBehind : register(t2);
Texture2D<float4> scene : register(t3);
Texture2D<float4> waterDepth : register(t4);
SamplerState normalSampler : register(s0);
SamplerState mirrorSampler : register(s1);
SamplerState behindSampler : register(s2);
SamplerState sceneSampler : register(s3);
SamplerState waterDepthSampler : register(s4);

Texture2D<float4> liquid : register(t0);
Texture2D<float4> flows : register(t1);
SamplerState liquidSampler : register(s0);
SamplerState flowSampler : register(s1);

float3 Lit(float3 normal)
{
    return lightColour * saturate(dot(normal, light) * 0.75 + 0.25);
}

float4 Water(PixelInput input) : SV_Target0
{
    const float2 own = input.texcoord0.xy;
    const float z = ViewDepth(Arranged(waterDepth.Sample(waterDepthSampler, own), 4).x, depthToView.zw);
    const float3 inView = float3(input.texcoord1.xy * z * depthToView.xy, z);
    const float3 normal = Arranged(normals.Sample(normalSampler, own), 0).xyz;

    // The scene behind it is shifted by the waves, turned back at the screen's edges.
    const float2 shifted = own - normal.xy * kShift * rsqrt(-z);
    const float2 place = shifted >= 1.0 ? 2.0 - shifted : abs(shifted);
    const float behind = z - ViewDepth(Arranged(depthBehind.Sample(behindSampler, place), 2).x, depthToView.zw);
    const float fog = saturate(0.72 - exp2(behind * -0.5) * 0.7);
    const float3 colour = lerp(Arranged(scene.Sample(sceneSampler, place), 3).xyz, kFogColour, fog);

    const float4 mirrorPosition = float4(MirroredPoint(inView, normal, upInView), 1.0);
    const float2 mirrorPlace = float2(dot(mirrorPosition, c[64]), dot(mirrorPosition, c[65])) /
                                   dot(mirrorPosition, c[66]) * float2(0.5, -0.5) + 0.5;
    const float3 reflection = Arranged(mirrored.Sample(mirrorSampler, mirrorPlace), 1).xyz * Lit(normal);
    const float facing = saturate(dot(-Normalized(inView), normal));
    const float share = pow(saturate(1.15 - facing), 8.0);
    return Tested(float4(lerp(colour, reflection, share), 1.0));
}

struct LiquidOutput
{
    float4 colour : SV_Target0;
    float4 motion : SV_Target1; // the flow's direction in view, then how far it moves on the screen
};

float2 OnScreen(float2 clip)
{
    return clip * float2(0.5, -0.5) + 0.5;
}

LiquidOutput Liquid(PixelInput input)
{
    LiquidOutput output;
    const float2 own = input.texcoord0.xy;
    const float z = input.texcoord0.z;
    const float2 clip = input.texcoord1.xy / input.texcoord1.w;
    const float2 clipBefore = input.texcoord2.xy / input.texcoord2.w;
    const float2 slopes = input.texcoord4.xy;
    const float2 flow = Arranged(flows.Sample(flowSampler, own), 1).xy;

    const float2 smear = Normalized(flow) * smearStep;
    float3 colour = 0.0;
    [unroll]
    for (uint i = 0; i < kSmearSteps; ++i)
        colour += Arranged(liquid.Sample(liquidSampler, own * kSmearRepeat + smear * i), 0).xyz;
    colour *= Lit(Normalized(input.texcoord3.xyz)) / kSmearSteps;

    const float2 place = OnScreen(clip);
    const float behind = z - ViewDepth(Arranged(depthBehind.Sample(behindSampler, place), 2).x, liquidDepthRange);
    const float opacity = saturate(behind * kLiquidOpacityPerDepth + kLiquidOpacity);
    const float3 sceneColour = Arranged(scene.Sample(sceneSampler, place), 3).xyz;
    output.colour = Tested(float4(lerp(sceneColour, colour, opacity), 1.0));

    // The liquid flows along its slopes.
    const float3 flowInWorld = float3(flow.x, dot(flow, slopes), flow.y);
    const float2 flowInView = float2(dot(-flowInWorld, rightInWorld), dot(-flowInWorld, upInWorld));
    output.motion.xy = Normalized(flowInView) * 0.5 + 0.5;
    output.motion.zw = saturate(flowInView / -z * 25.0 + (clip - clipBefore) * 16.0 + 0.5);
    return output;
}
