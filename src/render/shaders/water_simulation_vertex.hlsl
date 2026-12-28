#include "vertex.hlsli"
#include "memory.hlsli"

// What the water's simulation is drawn with: whole textures, boxes that ask whether the water is seen, and waves.

Texture2D<float4> density : register(t0);
SamplerState densitySampler : register(s0);
RWByteAddressBuffer memory255 : register(u4);

Texture2D<float4> heights : register(t16);
SamplerState heightSampler_linear_t16 : register(s0);

Texture2D<float4> ground : register(t19);
SamplerState groundSampler_t19 : register(s3);
ByteAddressBuffer element_POSITION0_float3 : register(t96);
ByteAddressBuffer element_COLOR0_float3 : register(t97); // the direction of a wave, as long as it's fast

static float densityStep = c[254].x;

static const uint kSurveyRow = 192;
static float2 surveyHeightCoding = c[196].xy; // a scale and an offset
static float4 surveyArea = c[197];            // where it starts, and its size
static float4 surveyTexels = c[198];          // from one corner of its heights to the other, and the first corner

static const uint kWaveRow = 32;
static float4 waveToGround = c[36];
static float2 waveHeightCoding = c[52].xy;
static float3 eye = c[54].xyz;

struct PositionInput
{
    float2 position : POSITION0;
};

struct QuadInput
{
    float3 position : POSITION0;
    float2 coordinates : TEXCOORD0;
};

// ---- Whole textures and screens.

VertexOutput Screen(PositionInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(input.position, 0.0, 1.0));
    output.texcoord0.xy = input.position * float2(0.5, -0.5) + 0.5;
    return output;
}

VertexOutput Quad(QuadInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(input.position, 1.0));
    output.texcoord0.xy = input.coordinates;
    return output;
}

VertexOutput QuadWithPosition(QuadInput input)
{
    VertexOutput output = Quad(input);
    output.texcoord1.xy = input.position.xy;
    return output;
}

// One point that draws nothing: it writes the average of the 8 x 8 densities for the game to read.
VertexOutput ExportAverageDensity()
{
    const uint kTexels = 8;
    float sum = 0.0;
    [unroll]
    for (uint y = 0; y < kTexels; ++y)
    {
        [unroll]
        for (uint x = 0; x < kTexels; ++x)
            sum += Arranged(density.SampleLevel(densitySampler, float2(x, y) * densityStep, 0.0), 0).x;
    }
    Export(memory255, c[255], 0, sum / (kTexels * kTexels));

    VertexOutput output = (VertexOutput)0;
    Place(output, 0.0);
    return output;
}

// ---- Boxes around the water, from a bit below its lowest height to a bit above its highest.

float SurveyHeightAt(float2 at)
{
    return Arranged(heights.SampleLevel(heightSampler_linear_t16, at, 0.0), 16).x;
}

float2 LowestAndHighest(float4 four)
{
    const float4 height = four * surveyHeightCoding.x + surveyHeightCoding.y;
    return float2(min(min(height.x, height.y), min(height.z, height.w)),
                  max(max(height.x, height.y), max(height.z, height.w)));
}

VertexOutput SurveyVertex(float2 share, float height)
{
    const float2 place = share * surveyArea.zw + surveyArea.xy;
    VertexOutput output = (VertexOutput)0;
    Place(output, mul(Rows4(kSurveyRow), float4(place.x, height, place.y, 1.0)));
    return output;
}

VertexOutput CoarseSurvey(float3 position : POSITION0)
{
    const float2 first = surveyTexels.zw;
    const float2 second = first + surveyTexels.xy;
    const float2 range = LowestAndHighest(float4(SurveyHeightAt(first), SurveyHeightAt(float2(second.x, first.y)),
                                                 SurveyHeightAt(float2(first.x, second.y)), SurveyHeightAt(second)));
    return SurveyVertex(position.xz, position.y > 0.0 ? range.y + 10.0 : range.x - 10.0);
}

// This box also has vertices at the highest height itself.
VertexOutput FineSurvey(float3 position : POSITION0)
{
    const float2 range = LowestAndHighest(float4(SurveyHeightAt(0.5), SurveyHeightAt(float2(0.75, 0.25)),
                                                 SurveyHeightAt(float2(0.25, 0.75)), SurveyHeightAt(0.75)));
    const float height = position.y == 0.0 ? range.y : position.y > 0.0 ? range.y + 5.0 : range.x - 5.0;
    return SurveyVertex(position.xz, height);
}

// ---- Waves: a quad for each point, along the way it goes and turned towards the eye.

struct WaveOutput
{
    VertexOutput vertex;
    float cullDistance : CULL_DISTANCE;
};

WaveOutput Wave(uint id : SV_VertexID)
{
    const uint number = id + baseVertex;
    const uint corner = number % 4;
    const uint wave = number / 4;
    const float2 coordinates = float2(corner == 1 || corner == 2, corner >= 2);
    const float3 centre = asfloat(element_POSITION0_float3.Load3(ElementAt(0, wave)));
    const float3 velocity = asfloat(element_COLOR0_float3.Load3(ElementAt(1, wave)));

    const float3 along = Normalized(velocity);
    const float3 across = Normalized(cross(Normalized(centre - eye), along));
    const float strength = saturate(length(velocity) * 0.1 + 0.075);
    const float4x4 toScreen = Rows4(kWaveRow);
    const float distance = dot(toScreen[3], float4(centre, 1.0));
    const float2 size = (strength * float2(3.5, 0.5) + 0.05) * (distance >= 20.0 ? 1.0 : abs(distance) * 0.05);

    float3 position = centre;
    position += along * (coordinates.x * 2.0 - 1.0) * size.x;
    position += across * (coordinates.y - 0.5) * size.y;
    position.y += 0.001;

    // One high above the ground is opaque, and the others are the more so the faster they are.
    const float2 groundAt = saturate(centre.xz * waveToGround.xz + waveToGround.yw);
    const float groundHeight = Arranged(ground.SampleLevel(groundSampler_t19, groundAt, 0.0), 19).x;
    const float above = saturate(centre.y - (groundHeight * waveHeightCoding.x + waveHeightCoding.y));

    WaveOutput output = (WaveOutput)0;
    Place(output.vertex, mul(toScreen, float4(position, 1.0)));
    output.vertex.texcoord0.xy = coordinates;
    output.vertex.texcoord0.z = lerp(saturate(strength * 0.15 + 0.02), 1.0, above * above);
    output.cullDistance = strength == 0.0 ? kCulled : 1.0;
    return output;
}
