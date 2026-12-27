// Smooths the edges in the finished picture, a graphics option of the port's own: FXAA in one pass, or SMAA in three.
// render::EdgeConstants is b0. The vertex shader is occlusion.hlsl's.
cbuffer EdgeConstants : register(b0)
{
    float4 size; // one over the picture's width and height, and those
};

Texture2D picture : register(t0);
Texture2D edges : register(t1);
Texture2D edgeWeights : register(t2);
Texture2D areas : register(t3);
Texture2D searches : register(t4);
SamplerState smooth : register(s0);
SamplerState exact : register(s1);

#define SMAA_RT_METRICS size
#define SMAA_PRESET_ULTRA
#define SMAA_CUSTOM_SL
#define SMAATexture2D(tex) Texture2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, place) tex.SampleLevel(smooth, place, 0)
#define SMAASampleLevelZeroPoint(tex, place) tex.SampleLevel(exact, place, 0)
#define SMAASampleLevelZeroOffset(tex, place, offset) tex.SampleLevel(smooth, place, 0, offset)
#define SMAASample(tex, place) tex.SampleLevel(smooth, place, 0)
#define SMAASamplePoint(tex, place) tex.SampleLevel(exact, place, 0)
#define SMAASampleOffset(tex, place, offset) tex.SampleLevel(smooth, place, 0, offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#include "../../../thirdparty/smaa/SMAA.hlsl"

float2 FindEdges(float4 position : SV_Position) : SV_Target0
{
    const float2 place = position.xy * size.xy;
    float4 around[3];
    SMAAEdgeDetectionVS(place, around);
    return SMAALumaEdgeDetectionPS(place, around, picture);
}

float4 WeighEdges(float4 position : SV_Position) : SV_Target0
{
    const float2 place = position.xy * size.xy;
    float2 pixel;
    float4 around[3];
    SMAABlendingWeightCalculationVS(place, pixel, around);
    return SMAABlendingWeightCalculationPS(place, pixel, around, edges, areas, searches, 0.0);
}

float4 BlendEdges(float4 position : SV_Position) : SV_Target0
{
    const float2 place = position.xy * size.xy;
    float4 around;
    SMAANeighborhoodBlendingVS(place, around);
    return SMAANeighborhoodBlendingPS(place, around, picture, edgeWeights);
}

static const float kLeastContrast = 0.0312;
static const float kLeastShare = 0.125; // of the brightest pixel around
static const float kSubpixel = 0.75;
static const int kSteps = 12;
static const float kStepSizes[kSteps] = {1.0, 1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0};

float Brightness(float3 colour)
{
    return dot(colour, float3(0.299, 0.587, 0.114));
}

float BrightnessAt(float2 place)
{
    return Brightness(picture.SampleLevel(smooth, place, 0.0).xyz);
}

// Finds the edge's direction and how far its ends are, and moves the sample across it by how near the closer end is.
float4 SmoothQuickly(float4 position : SV_Position) : SV_Target0
{
    const float2 place = position.xy * size.xy;
    const float2 x = float2(size.x, 0.0);
    const float2 y = float2(0.0, size.y);
    const float4 colour = picture.SampleLevel(exact, place, 0.0);
    const float middle = Brightness(colour.xyz);
    const float up = BrightnessAt(place - y);
    const float down = BrightnessAt(place + y);
    const float left = BrightnessAt(place - x);
    const float right = BrightnessAt(place + x);
    const float most = max(middle, max(max(up, down), max(left, right)));
    const float least = min(middle, min(min(up, down), min(left, right)));
    const float contrast = most - least;
    [branch]
    if (contrast < max(kLeastContrast, most * kLeastShare))
        return colour;

    const float upLeft = BrightnessAt(place - x - y);
    const float upRight = BrightnessAt(place + x - y);
    const float downLeft = BrightnessAt(place - x + y);
    const float downRight = BrightnessAt(place + x + y);
    const float rows = 2.0 * abs(up + down - 2.0 * middle) + abs(upLeft + downLeft - 2.0 * left) +
                       abs(upRight + downRight - 2.0 * right);
    const float columns = 2.0 * abs(left + right - 2.0 * middle) + abs(upLeft + upRight - 2.0 * up) +
                          abs(downLeft + downRight - 2.0 * down);
    const bool isLevel = rows >= columns;

    const float before = isLevel ? up : left;
    const float after = isLevel ? down : right;
    const bool isBefore = abs(before - middle) >= abs(after - middle);
    const float slope = 0.25 * max(abs(before - middle), abs(after - middle));
    const float2 across = (isLevel ? y : x) * (isBefore ? -1.0 : 1.0);
    const float2 along = isLevel ? x : y;
    const float onEdge = 0.5 * (middle + (isBefore ? before : after));

    const float2 start = place + 0.5 * across;
    float2 distances = 0.0; // to the ends, back and forth
    float2 differences = 0.0;
    bool2 isDone = false;
    [loop]
    for (int i = 0; i < kSteps && !all(isDone); ++i)
    {
        if (!isDone.x)
        {
            distances.x += kStepSizes[i];
            differences.x = BrightnessAt(start - along * distances.x) - onEdge;
            isDone.x = abs(differences.x) >= slope;
        }
        if (!isDone.y)
        {
            distances.y += kStepSizes[i];
            differences.y = BrightnessAt(start + along * distances.y) - onEdge;
            isDone.y = abs(differences.y) >= slope;
        }
    }
    const float closer = min(distances.x, distances.y);
    const float difference = distances.x < distances.y ? differences.x : differences.y;
    const bool isRightSide = (difference < 0.0) != (middle < onEdge);
    const float byEdge = isRightSide ? 0.5 - closer / (distances.x + distances.y) : 0.0;

    const float average = (2.0 * (up + down + left + right) + upLeft + upRight + downLeft + downRight) / 12.0;
    const float share = smoothstep(0.0, 1.0, saturate(abs(average - middle) / contrast));
    const float moved = max(byEdge, share * share * kSubpixel);
    return float4(picture.SampleLevel(smooth, place + across * moved, 0.0).xyz, colour.w);
}
