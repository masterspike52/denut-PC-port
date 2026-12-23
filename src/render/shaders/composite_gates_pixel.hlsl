#include "composite.hlsli"

// What marks places in the world: the checkpoints' gates and the walls round a region.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);

// ---- AirGateEffect.

Texture2D<float4> trailWaves : register(t1);
SamplerState trailWavesSampler : register(s1);

static float middleScroll = c[0].x;

// The gate's middle, which fades out over its last quarter.
float4 CheckpointCircle(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float seen = Arranged(image.Sample(imageSampler, float2(place.x, place.y + middleScroll)), 0).x;
    return Tested(float4(input.colour0.xyz, input.colour0.w * seen * saturate(place.y * 4.0)));
}

float4 CheckpointTrail(PixelInput input) : SV_Target0
{
    static const float kWaves = 0.2;
    const float2 wave = Arranged(trailWaves.Sample(trailWavesSampler, input.texcoord1.xy), 1).xy * kWaves;
    const float seen = Arranged(image.Sample(imageSampler, input.texcoord0.xy + wave), 0).x;
    return Tested(float4(input.colour0.xyz, input.colour0.w * seen));
}

// ---- RegionWalls.

Texture2D<float4> sceneDepth : register(t1);
SamplerState sceneDepthSampler_point : register(s1);

static float4 rimColour = c[0];
static float4 projection = c[1];
static float rimLean = c[2].x;   // how much farther the rim counts, by the way the camera looks up or down
static float rimHeight = c[2].y; // in pixels at a distance of one
static float2 tileCorner = c[3].xy;

// The walls' rim shows only where the ground a little below it on the screen is nearer than the wall.
float4 RegionBorder(PixelInput input) : SV_Target0
{
    const float distance = input.texcoord0.z;
    const float bright = Arranged(image.Sample(imageSampler, input.texcoord0.xy), 0).x * 0.4 + 0.4;
    float2 pixel = floor(input.position.xy) + tileCorner;
    pixel.y += rimHeight / distance;
    const float2 depthPlace = pixel / SizeOf(sceneDepth);
    const float depth = Arranged(sceneDepth.Sample(sceneDepthSampler_point, depthPlace), 1).x;
    const float behind = distance + distance * rimLean + ViewZ(1.0 - depth, projection);
    // The game takes the colour's alpha for its blue.
    return Tested(behind >= 0.0 ? float4(rimColour.xyw * bright, 1.0) : 0.0);
}
