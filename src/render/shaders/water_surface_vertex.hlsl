#include "water_patches.hlsli"
#include "water_surface.hlsli"

// The surface of the levels' water: a swell from a volume of heights, and ripples that run to the shore.

static const float kRipplesToShore = 4.77;
static const float kMeshRippleSpeed = 0.5;
static const float kSheetEdge = 1.0;

static float layerHeight = c[230].x;
static float rippleSpeed = c[231].x; // for a volume of ripples it's the frame
static float swellPhaseSpread = c[241].x;
static float blurByDistance = c[241].z;
static float swellPhase = c[248].x;
static float swellScale = c[248].z;
static float rippleHeight = c[253].x;
static float time = c[253].y;
static float swellHeight = c[253].z;

ByteAddressBuffer element_POSITION0_float3 : register(t96);
ByteAddressBuffer element_POSITION1_float3 : register(t97);
ByteAddressBuffer element_POSITION2_float3 : register(t98);
ByteAddressBuffer element_POSITION3_float3 : register(t99);

Texture2DArray<float4> swellVolume : register(t0);
Texture2D<float4> ripples : register(t1);
Texture2DArray<float4> rippleFrames : register(t1);
Texture2D<float4> waveMap : register(t4); // green: the swell's phase, blue: how much it ripples, alpha: the shore
Texture2D<float4> holeMask : register(t5);
Texture2D<float4> meshRipples : register(t9);
SamplerState swellSampler_linear_miplinear_volumelinear : register(s0);
SamplerState rippleSampler_linear_miplinear : register(s1);
SamplerState rippleFrameSampler_linear_miplinear_volumelinear : register(s1);
SamplerState phaseSampler_linear_mippoint : register(s4);
SamplerState holeSampler_linear_miplinear : register(s5);
SamplerState waveSampler_linear_miplinear_t4 : register(s6);
SamplerState meshRippleSampler_linear_miplinear : register(s9);

struct Waves
{
    float2 place;    // on the sheet
    float swell;     // its height
    float shore;     // from 0 to 1 at the shore
    float rippling;  // how much of the height is the ripples'
    float hole;      // where there's no water
};

Waves WavesAt(float3 position)
{
    Waves waves;
    waves.place = OnSheet(position);
    const float phase = Arranged(waveMap.SampleLevel(phaseSampler_linear_mippoint, waves.place, 0.0), 4).y;
    const float level = distance(position, eye) * blurByDistance;
    const float4 map = Arranged(waveMap.SampleLevel(waveSampler_linear_miplinear_t4, waves.place, level), 4);
    const float3 swellPlace = float3(position.xz * swellScale, phase * swellPhaseSpread + swellPhase);
    waves.swell = SampleStackLevel(swellVolume, swellSampler_linear_miplinear_volumelinear, swellPlace, level, 0).x *
                  swellHeight;
    waves.shore = map.w;
    waves.rippling = map.w * map.z;
    waves.hole = Arranged(holeMask.SampleLevel(holeSampler_linear_miplinear, waves.place, 0.0), 5).z;
    return waves;
}

VertexOutput OnWaves(float3 position, Waves waves, float ripple)
{
    VertexOutput output = (VertexOutput)0;
    position.y += lerp(waves.swell, ripple * rippleHeight, waves.rippling) * (1.0 - waves.hole) + layerHeight;
    Place(output, mul(Rows4(kClipRow), float4(position, 1.0)));
    output.texcoord0 = float4(position, 1.0);
    output.texcoord1.xy = waves.place;
    return output;
}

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

float3 GridPoint(TriangleInput input)
{
    return PointAt(element_POSITION0_float3, 0, input.number) * input.weights.z +
           PointAt(element_POSITION1_float3, 1, input.number) * input.weights.y +
           PointAt(element_POSITION2_float3, 2, input.number) * input.weights.x;
}

PatchOutput Sheet(QuadInput input)
{
    PatchOutput output;
    const float3 position = SheetPoint(input);
    const Waves waves = WavesAt(position);
    const float phase = waves.shore * kRipplesToShore - rippleSpeed * time;
    const float ripple = Arranged(ripples.SampleLevel(rippleSampler_linear_miplinear, phase.xx, 0.0), 1).y;
    output.vertex = OnWaves(position, waves, ripple);
    output.cullDistance = waves.hole != 0.0 ? kCulled : 1.0;
    return output;
}

// The ripples are animated instead of moved.
PatchOutput SheetWithRippleFrames(QuadInput input)
{
    PatchOutput output;
    const float3 position = SheetPoint(input);
    const Waves waves = WavesAt(position);
    const float3 place = float3(waves.shore, waves.shore, rippleSpeed);
    const float ripple =
        SampleStackLevel(rippleFrames, rippleFrameSampler_linear_miplinear_volumelinear, place, 0.0, 1).x;
    output.vertex = OnWaves(position, waves, ripple);
    output.cullDistance = waves.hole != 0.0 ? kCulled : 1.0;
    return output;
}

VertexOutput OnMeshWaves(float3 position)
{
    const Waves waves = WavesAt(position);
    const float phase = waves.shore * kRipplesToShore - time * kMeshRippleSpeed;
    const float ripple = Arranged(meshRipples.SampleLevel(meshRippleSampler_linear_miplinear, phase.xx, 0.0), 9).y;
    return OnWaves(position, waves, ripple);
}

VertexOutput Grid(TriangleInput input)
{
    return OnMeshWaves(GridPoint(input));
}

VertexOutput GridUntessellated(float3 position : POSITION0)
{
    return OnMeshWaves(position);
}

// The swamp's two textures turn and move by themselves; each has two rows.
VertexOutput Swamp(TriangleInput input)
{
    VertexOutput output = OnMeshWaves(GridPoint(input));
    const float3 place = float3(output.texcoord0.xz, 1.0);
    output.texcoord1 = float4(dot(place, c[226].xyz), dot(place, c[227].xyz), dot(place, c[228].xyz),
                              dot(place, c[229].xyz));
    return output;
}
