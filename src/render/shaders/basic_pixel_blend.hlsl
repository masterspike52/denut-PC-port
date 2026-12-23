#include "pixel.hlsli"

// Several textures put together.

Texture2D<float4> image0 : register(t0);
Texture2D<float4> image1 : register(t1);
Texture2D<float4> image2 : register(t2);
Texture2D<float4> image3 : register(t3);
SamplerState image0Sampler : register(s0);
SamplerState image1Sampler : register(s1);
SamplerState image2Sampler : register(s2);
SamplerState image3Sampler : register(s3);

static float2 shares = c[0].xy; // how much of the first two textures there is
static float2 white = c[1].xy;  // how white all of it gets, and how much of the rest is left

static float3 lineLow = c[0].xyz; // the front end's colour between the hologram's lines
static float3 lineSpan = c[1].xyz;
static float2 frontShares = c[2].xy; // of the front end in the lines' colour, and as it is

struct ColourAndDepth
{
    float4 colour : SV_Target0;
    float depth : SV_Depth;
};

float4 First(float2 coordinates)
{
    return Arranged(image0.Sample(image0Sampler, coordinates), 0);
}

float4 Second(float2 coordinates)
{
    return Arranged(image1.Sample(image1Sampler, coordinates), 1);
}

float4 Third(float2 coordinates)
{
    return Arranged(image2.Sample(image2Sampler, coordinates), 2);
}

float4 Fourth(float2 coordinates)
{
    return Arranged(image3.Sample(image3Sampler, coordinates), 3);
}

float4 AddTwoTextures(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    return Tested(First(place) + Second(place));
}

float4 AddFourTextures(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    return Tested(First(place) + Second(place) + Third(place) + Fourth(place));
}

// The game's additiveblend, whatever its name says.
float4 MultiplyTwoTextures(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    return Tested(First(place) * Second(place));
}

float4 BlendTwoPlaces(PixelInput input) : SV_Target0
{
    return Tested(First(input.texcoord0.xy) * shares.x + Second(input.texcoord1.xy) * shares.y);
}

float4 BlendToWhite(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float4 blend = First(place) * shares.x + Second(place) * shares.y;
    return Tested(float4(blend.xyz * white.y + white.x, blend.w));
}

float4 MaskedTexture(PixelInput input) : SV_Target0
{
    const float4 colour = First(input.texcoord0.xy);
    return Tested(float4(colour.xyz, colour.w * Second(input.texcoord1.xy).w));
}

ColourAndDepth TextureAndDepth(PixelInput input)
{
    ColourAndDepth output;
    output.colour = Tested(First(input.texcoord0.xy));
    output.depth = Second(input.texcoord0.xy).x;
    return output;
}

// The front end over the frame from before it, as a hologram of lines.
float4 HologramLines(PixelInput input) : SV_Target0
{
    const float3 before = First(input.texcoord0.xy).xyz;
    const float4 front = Second(input.texcoord0.xy);
    const float lines = Third(input.texcoord1.xy).x;
    const float brightness = dot(front.xyz, float3(0.3, 0.59, 0.11));
    const float3 glow = (lines * lineSpan + lineLow) * brightness;
    const float3 shown = glow * frontShares.x + front.xyz * frontShares.y;
    return Tested(float4(lerp(before, shown, front.w), 0.0));
}
