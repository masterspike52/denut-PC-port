#include "pixel.hlsli"

// The pictures between the passes, blurred or made smaller, and their edges.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);
SamplerState imageSampler_linear : register(s0);
SamplerState imageSampler_point : register(s0);

static const uint kSteps = 8; // constants 0 to 7: from a pixel to the others that its blur reads

static float3 boxWeights = c[8].xyz; // the pixel's own, the first four steps' and the last four's
static float4 boxGain = c[9];
static float4 lineGain = c[11];

float4 ImageAt(float2 place)
{
    return Arranged(image.Sample(imageSampler, place), 0);
}

// Only the first alphaSteps steps count for the alpha.
float4 BoxBlur(float2 place, uint alphaSteps)
{
    float4 sum = ImageAt(place) * boxWeights.x;
    [unroll]
    for (uint i = 0; i < kSteps; ++i)
    {
        const float4 value = ImageAt(place + c[i].xy) * (i < 4 ? boxWeights.y : boxWeights.z);
        sum.xyz += value.xyz;
        if (i < alphaSteps)
            sum.w += value.w;
    }
    return sum;
}

float4 GaussianBlur(PixelInput input) : SV_Target0
{
    return Tested(BoxBlur(input.texcoord0.xy, kSteps));
}

float4 GaussianBlurWithGain(PixelInput input) : SV_Target0
{
    return Tested(BoxBlur(input.texcoord0.xy, 1) * boxGain);
}

// Constants 8 to 10 have the weights of nine pixels in a line, whose fifth is the pixel itself.
float LineWeight(uint number)
{
    return c[8 + number / 4][number % 4];
}

float4 SeparableGaussianBlur(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    float4 sum = ImageAt(place) * LineWeight(4);
    [unroll]
    for (uint i = 0; i < kSteps; ++i)
    {
        const float4 value = ImageAt(place + c[i].xy) * LineWeight(i < 4 ? i : i + 1);
        sum.xyz += value.xyz;
        if (i == 0)
            sum.w += value.w;
    }
    return Tested(sum * lineGain);
}

// Four places two pixels apart, each of which the filter makes of four pixels.
float4 QuickBlurFrom(float2 place, int2 first)
{
    float3 sum = 0.0;
    [unroll]
    for (int i = 0; i < 4; ++i)
        sum += Arranged(image.Sample(imageSampler_linear, place, first + 2 * int2(i & 1, i >> 1)), 0).xyz;
    return float4(sum / 4.0, 1.0);
}

float4 QuickBlur(PixelInput input) : SV_Target0
{
    return Tested(QuickBlurFrom(input.texcoord0.xy, int2(-1, -1)));
}

float4 QuickBlurOffset(PixelInput input) : SV_Target0
{
    return Tested(QuickBlurFrom(input.texcoord0.xy, int2(0, 0)));
}

float4 Downsample(PixelInput input) : SV_Target0
{
    float2 size;
    image.GetDimensions(size.x, size.y);
    return Tested(Arranged(image.Sample(imageSampler_linear, input.texcoord0.xy + 0.5 / size), 0));
}

// How much the red or the alpha changes between two pixels on opposite sides of this one.
float EdgeAcross(float2 place, int2 side)
{
    const float4 there = Arranged(image.Sample(imageSampler_point, place, side), 0);
    const float4 opposite = Arranged(image.Sample(imageSampler_point, place, -side), 0);
    const float2 change = abs(there.xw - opposite.xw);
    return max(change.x, change.y);
}

float4 EdgeDetect(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float straight = max(EdgeAcross(place, int2(1, 0)), EdgeAcross(place, int2(0, 1)));
    const float diagonal = max(EdgeAcross(place, int2(1, 1)), EdgeAcross(place, int2(1, -1)));
    return Tested(max(straight, diagonal));
}
