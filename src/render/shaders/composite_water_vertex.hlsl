#include "water_patches.hlsli"
#include "water_surface.hlsli"

// The level's sheet of water with its swell and ripples, and where it has one, the lift of a current.

static const float kSheetEdge = 1.0;

ByteAddressBuffer element_POSITION0_float3 : register(t96); // a patch's corners: the first, along u, along v, across
ByteAddressBuffer element_POSITION1_float3 : register(t97);
ByteAddressBuffer element_POSITION2_float3 : register(t98);
ByteAddressBuffer element_POSITION3_float3 : register(t99);

Texture2DArray<float4> swellVolume : register(t0);
Texture2DArray<float4> rippleFrames : register(t1);
Texture2D<float4> waveMap : register(t4); // green: the swell's phase, blue: how much it ripples, alpha: the shore
Texture2D<float4> holeMask : register(t5);
Texture2DArray<float4> currentWaves : register(t10); // by the distance from the current's middle, and by time
SamplerState swellSampler_linear_miplinear_volumelinear : register(s0);
SamplerState rippleSampler_linear_miplinear_volumelinear : register(s1);
SamplerState phaseSampler_linear_mippoint : register(s4);
SamplerState holeSampler_linear_miplinear : register(s5);
SamplerState waveSampler_linear_miplinear_t4 : register(s6);
SamplerState currentSampler_linear_miplinear_volumelinear : register(s10);

static float currentHeight = c[227].x;
static float currentLevel = c[227].y; // the volume's mip level
static float2 currentCentre = c[228].xy;
static float currentPerDistance = c[228].z;
static float currentFrame = c[228].w;
static float layerHeight = c[230].x;
static float rippleFrame = c[231].x;
static float swellPhaseSpread = c[241].x;
static float blurByDistance = c[241].z;
static float swellPhase = c[248].x;
static float swellScale = c[248].z;
static float rippleHeight = c[253].x;
static float swellHeight = c[253].z;

float3 PointAt(ByteAddressBuffer from, uint element, float number)
{
    return asfloat(from.Load3(ElementAt(element, uint(number))));
}

float3 SheetPoint(QuadInput input)
{
    const float number = input.numberAndPlace.x;
    const float2 place = PlaceInQuad(input);
    const float3 near = lerp(PointAt(element_POSITION0_float3, 0, number), PointAt(element_POSITION1_float3, 1, number),
                             place.x);
    const float3 far = lerp(PointAt(element_POSITION2_float3, 2, number), PointAt(element_POSITION3_float3, 3, number),
                            place.x);
    return PulledToEye(lerp(near, far, place.y), kSheetEdge);
}

float CurrentLift(float2 place)
{
    const float away = saturate(distance(place, currentCentre) * currentPerDistance);
    const float3 at = float3(away, away, currentFrame);
    return SampleStackLevel(currentWaves, currentSampler_linear_miplinear_volumelinear, at, currentLevel, 10).x *
           currentHeight;
}

PatchOutput WaterSheet(QuadInput input)
{
    // The bool 131 is one of the pixel shaders', which this shader asks too.
    const bool hasCurrent = (boolConstants[1].x & 8) != 0;
    float3 position = SheetPoint(input);

    const float2 onSheet = OnSheet(position);
    const float level = distance(position, eye) * blurByDistance;
    const float phase = Arranged(waveMap.SampleLevel(phaseSampler_linear_mippoint, onSheet, 0.0), 4).y;
    const float4 map = Arranged(waveMap.SampleLevel(waveSampler_linear_miplinear_t4, onSheet, level), 4);
    const float hole = Arranged(holeMask.SampleLevel(holeSampler_linear_miplinear, onSheet, 0.0), 5).z;

    const float3 swellPlace = float3(position.xz * swellScale, phase * swellPhaseSpread + swellPhase);
    const float swell =
        SampleStackLevel(swellVolume, swellSampler_linear_miplinear_volumelinear, swellPlace, level, 0).x;
    const float3 ripplePlace = float3(map.ww, rippleFrame);
    const float ripple =
        SampleStackLevel(rippleFrames, rippleSampler_linear_miplinear_volumelinear, ripplePlace, 0.0, 1).x;
    position.y += lerp(swell * swellHeight, ripple * rippleHeight, map.w * map.z) * (1.0 - hole) + layerHeight;
    if (hasCurrent)
        position.y += CurrentLift(position.xz);

    PatchOutput output = (PatchOutput)0;
    Place(output.vertex, mul(Rows4(kClipRow), float4(position, 1.0)));
    output.vertex.texcoord0 = float4(position, 1.0);
    output.vertex.texcoord1.xy = onSheet;
    output.cullDistance = hole != 0.0 ? kCulled : 1.0;
    return output;
}
