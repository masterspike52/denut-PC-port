#include "pixel.hlsli"

// Dials, gauges, boards and signs.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);

// ---- StatusDial's two pictures: the vertices' colour is how much of the full one there is.

Texture2D<float4> fullDial : register(t1);
SamplerState fullDialSampler : register(s1);

static float4 dialBrightness = c[0];

float4 StatusDialCompose(PixelInput input) : SV_Target0
{
    const float4 empty = Arranged(image.Sample(imageSampler, input.texcoord0.xy), 0);
    const float4 full = Arranged(fullDial.Sample(fullDialSampler, input.texcoord0.xy), 1);
    const float3 colour = lerp(empty.xyz, full.xyz, input.colour0.xyz) * dialBrightness.xyz;
    return Tested(float4(colour, input.colour0.w != 0.0 ? full.w : empty.w));
}

// ---- BanjoHealthIndicator's liquid: two layers of it that go against each other, their surfaces, and bubbles.

Texture2D<float4> liquid : register(t1);
Texture2D<float4> surface : register(t2);
Texture2D<float4> bubbles : register(t3);
SamplerState liquidSampler : register(s1);
SamplerState surfaceSampler : register(s2);
SamplerState bubblesSampler : register(s3);

static float4 liquidColour = c[0];
static float bubblesRise = c[1].x;

float4 HealthLiquid(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float2 first = input.texcoord1.xy;
    const float2 second = input.texcoord2.xy;
    const float down = input.texcoord3.y; // from the surface
    const float mask = Arranged(image.Sample(imageSampler, place), 0).w;
    const float4 bubble = Arranged(bubbles.Sample(bubblesSampler, float2(place.x, first.y + bubblesRise)), 3);
    const float thick = (Arranged(liquid.Sample(liquidSampler, first), 1).x +
                         Arranged(liquid.Sample(liquidSampler, second), 1).x) * 0.5;
    const float under = max(Arranged(surface.Sample(surfaceSampler, float2(first.x, down)), 2).x,
                            Arranged(surface.Sample(surfaceSampler, float2(second.x, down)), 2).x);
    const float4 colour = thick * liquidColour;
    return Tested(mask > 0.0 ? float4(lerp(colour.xyz, bubble.xyz, bubble.w), colour.w * under) : 0.0);
}

// ---- The World of Sport's scoreboard, whose first texture has a texel for each light.

Texture2D<float4> light : register(t1);
SamplerState lightSampler : register(s1);

float4 Scoreboard(PixelInput input) : SV_Target0
{
    static const float kLeastLit = 0.3;
    static const float kUnlit = 0.2;
    const float text = Arranged(image.Sample(imageSampler, input.texcoord0.xy), 0).x;
    const float4 bulb = Arranged(light.Sample(lightSampler, input.texcoord1.xy), 1);
    return Tested(text > kLeastLit ? bulb : bulb * kUnlit);
}

// ---- Signs.

float4 WaypointIndicator(PixelInput input) : SV_Target0
{
    const float4 colour = Arranged(image.Sample(imageSampler, input.texcoord0.xy), 0);
    return Tested(float4(colour.xyz, colour.w * 0.5));
}

static float pulses = c[192].x; // how many there have been

// Fades in and out once a pulse.
float4 PulsingImage(PixelInput input) : SV_Target0
{
    static const float kTwoPi = 6.2831855;
    const float strength = 0.5 - 0.5 * cos(frac(pulses) * kTwoPi);
    return Tested(Arranged(image.Sample(imageSampler, input.texcoord0.xy), 0) * strength);
}
