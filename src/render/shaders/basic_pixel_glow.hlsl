#include "pixel.hlsli"

// The glow of bright things: taken out of the picture, and put back over it once it's blurred.

Texture2D<float4> scene : register(t0);
SamplerState sceneSampler : register(s0);

static float3 bloom = c[0].xyz; // how much everything glows, while a pixel's alpha says how much it glows itself

float4 SceneAt(float2 place)
{
    return Arranged(scene.Sample(sceneSampler, place), 0);
}

float4 ExtractGlow(PixelInput input) : SV_Target0
{
    const float4 colour = SceneAt(input.texcoord0.xy);
    return Tested(float4(colour.xyz * (bloom + colour.w), 0.0));
}

// The brightest of four places round the pixel.
float4 ExtractGlowCone(PixelInput input) : SV_Target0
{
    float2 size;
    scene.GetDimensions(size.x, size.y);
    const float2 place = input.texcoord0.xy;
    const float4 first = SceneAt(place + float2(-1.0, -1.5) / size);
    float4 brightest = max(first, SceneAt(place + float2(-1.5, 1.0) / size));
    brightest = max(brightest, SceneAt(place + float2(1.0, 1.5) / size));
    brightest = max(brightest, SceneAt(place + float2(1.5, -1.0) / size));
    return Tested(brightest * brightest.w + float4(brightest.xyz * bloom, first.w));
}

// ---- The glow in four sizes, from the sharpest to the widest, over the scene, whose alpha stays.

Texture2D<float4> glow0 : register(t0);
Texture2D<float4> glow1 : register(t1);
Texture2D<float4> glow2 : register(t2);
Texture2D<float4> glow3 : register(t3);
Texture2D<float4> sharpScene : register(t4);
SamplerState glow0Sampler : register(s0);
SamplerState glow1Sampler : register(s1);
SamplerState glow2Sampler : register(s2);
SamplerState glow3Sampler : register(s3);
SamplerState sharpSceneSampler : register(s4);

static float4 glowShares = c[0];
static float antiWhiting = c[1].x;
static float4 tint = c[2];

float4 GlowAt(float2 place, float4 shares)
{
    return Arranged(glow0.Sample(glow0Sampler, place), 0) * shares.x +
           Arranged(glow1.Sample(glow1Sampler, place), 1) * shares.y +
           Arranged(glow2.Sample(glow2Sampler, place), 2) * shares.z +
           Arranged(glow3.Sample(glow3Sampler, place), 3) * shares.w;
}

float4 SharpSceneAt(float2 place)
{
    return Arranged(sharpScene.Sample(sharpSceneSampler, place), 4);
}

float4 GlowComposite(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float4 seen = SharpSceneAt(place);
    return Tested(float4(((GlowAt(place, glowShares) + seen) * tint).xyz, seen.w));
}

// Darkens what would be too bright as a whole, so that it keeps its hue. The widest glow gets the first share here.
float4 GlowCompositeAntiWhiting(PixelInput input) : SV_Target0
{
    const float4 seen = SharpSceneAt(input.texcoord0.xy);
    float4 colour = GlowAt(input.texcoord1.xy, glowShares.yzwx) + seen;
    const float over = max(max(colour.x, colour.y), max(colour.z, colour.w)) - 1.0;
    if (over > 0.0)
        colour /= 1.0 + over * antiWhiting;
    return Tested(float4((colour * tint).xyz, seen.w));
}
