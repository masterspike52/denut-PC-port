#include "pixel.hlsli"

// The passes of fxDynamicWater, which moves water over a ground as columns with a height and speeds between them.
// Nothing in the game's code draws them, so what the constants are is read from what the shaders do with them.

Texture2D<float4> velocities : register(t0);
Texture2D<float4> places : register(t0);
Texture2D<float4> ground : register(t0);
Texture2D<float4> columns : register(t0);
Texture2D<float4> heights : register(t1);
Texture2D<float4> flow : register(t1);
Texture2D<float4> current : register(t2);
SamplerState firstSampler : register(s0);
SamplerState firstSampler_linear : register(s0);
SamplerState firstSampler_point : register(s0);
SamplerState secondSampler : register(s1);
SamplerState secondSampler_linear : register(s1);
SamplerState secondSampler_point : register(s1);
SamplerState thirdSampler : register(s2);
SamplerState thirdSampler_linear : register(s2);

// A scale and an offset, from what a texture holds and in zw back to it.
static float4 heightCoding = c[32];
static float2 flowCoding = c[33].xy;
static float4 velocityCoding = c[34];
static float flowScale = c[36].x;

// The force on the water.
static float4 wave = c[39]; // its direction, where it is, and how strong
static float mostWaveDepth = c[40].x;
static float slopeScale = c[41].x;
static float dragScale = c[41].y;

static const float kMostOutflow = 0.25; // of the depth, as a column has four sides
static const float kPi = 3.141593;

float2 SizeOf(Texture2D<float4> image)
{
    float2 size;
    image.GetDimensions(size.x, size.y);
    return size;
}

float4 Encoded(float2 velocity)
{
    return float4(velocity * velocityCoding.z + velocityCoding.w, 1.0, 1.0);
}

// The nearest of so many places from 0 to 1.
float2 Snapped(float2 at, float steps)
{
    return floor(at * steps + 0.5) / steps;
}

float4 SetBoundaryCondition(PixelInput input) : SV_Target0
{
    return Tested(float4(c[32].xy, 0.0, 0.0));
}

// Where the water stands still it gets the speed from half a texel to the left.
float4 AdvectVelocity(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    const float2 left = at + float2(-0.5, 0.0) / SizeOf(velocities);
    const float2 leftVelocity = Arranged(velocities.Sample(firstSampler, left), 0).xy;
    const float2 velocity = Arranged(velocities.Sample(firstSampler, at), 0).xy;
    return Tested(float4(dot(velocity, velocity) == 0.0 ? leftVelocity : velocity, 1.0, 1.0));
}

// Moves the texture coordinates along, by at most so much, and not where the water is slow.
float4 AdvectPlaces(PixelInput input) : SV_Target0
{
    const float leastSpeed = c[34].x;
    const float mostSpeed = c[34].y;
    const float2 at = input.texcoord0.xy;
    const float2 size = SizeOf(flow);
    const float2 stored = Arranged(places.Sample(firstSampler, at + c[35].xy), 0).xy;
    const float2 coded = float2(
        Arranged(flow.Sample(secondSampler_linear, at + float2(-0.5, 0.0) / size), 1).x,
        Arranged(flow.Sample(secondSampler_linear, at + float2(0.0, -0.5) / size), 1).y);
    const float2 velocity = coded * flowCoding.x + flowCoding.y;
    const float speed = length(velocity);
    const float distance = min(speed > leastSpeed ? speed : 0.0, mostSpeed) * c[34].z;
    const float2 own = at * c[32].x + c[32].y + stored * c[32].z;
    return Tested(float4(own + Normalized(velocity) * distance, 1.0, 1.0));
}

// ---- The heights.

// What flows in through a column's right and lower sides, less what flows out through the others.
float4 HeightAfterFlow(float2 at, float2 flowAt)
{
    const float2 own = Arranged(flow.Sample(secondSampler_point, flowAt), 1).xy;
    const float left = Arranged(flow.Sample(secondSampler_point, flowAt, int2(-1, 0)), 1).x;
    const float above = Arranged(flow.Sample(secondSampler_point, flowAt, int2(0, -1)), 1).y;
    const float4 speeds = (float4(own, left, above) * flowCoding.x + flowCoding.y) * flowScale;
    const float change = speeds.x + speeds.y - speeds.z - speeds.w;
    const float height = Arranged(columns.Sample(firstSampler_point, at), 0).x * heightCoding.x + heightCoding.y;
    return float4((height + change) * heightCoding.z + heightCoding.w, 0.0, 1.0, 1.0);
}

float4 CoarseApplyVelocity(PixelInput input) : SV_Target0
{
    return Tested(HeightAfterFlow(input.texcoord0.xy, input.texcoord0.xy));
}

float4 ApplyVelocity(PixelInput input) : SV_Target0
{
    return Tested(HeightAfterFlow(input.texcoord0.xy, input.texcoord0.xy - c[34].xy));
}

struct GroundOutput
{
    float4 height : SV_Target0;
    float4 surface : SV_Target1;
};

// The game's copy of this one takes every height times zero, so only what the flow changes is left.
GroundOutput GroundApplyVelocity(PixelInput input)
{
    const float2 at = input.texcoord0.xy;
    const float2 own = Arranged(current.Sample(thirdSampler, at), 2).xy;
    const float left = Arranged(current.Sample(thirdSampler, at, int2(-1, 0)), 2).x;
    const float above = Arranged(current.Sample(thirdSampler, at, int2(0, -1)), 2).y;
    const float change = (own.x + own.y - left - above) * 0.1;
    GroundOutput output;
    output.height = Tested(float4(change, 0.0, 1.0, 1.0));
    output.surface = float4(change, 0.0, 1.0, 1.0);
    return output;
}

// ---- The speeds.

// The velocity from the texels on both sides, for the right and the lower side of the column.
float2 Dragged(float2 at)
{
    const float2 size = SizeOf(current);
    const float2 after = float2(Arranged(current.Sample(thirdSampler_linear, at + float2(0.5, 0.0) / size), 2).x,
                                Arranged(current.Sample(thirdSampler_linear, at + float2(0.0, 0.5) / size), 2).y);
    const float2 before = float2(Arranged(current.Sample(thirdSampler_linear, at + float2(-0.5, 0.0) / size), 2).x,
                                 Arranged(current.Sample(thirdSampler_linear, at + float2(0.0, -0.5) / size), 2).y);
    const float2 sum = (after * velocityCoding.x + velocityCoding.y) + (before * velocityCoding.x + velocityCoding.y);
    return sum * dragScale;
}

// No more may leave than a part of the depth on the side that it comes from: the column's own, right and below.
float2 HeldByDepth(float2 velocity, float3 depth)
{
    const float3 most = depth * kMostOutflow;
    return velocity >= 0.0 ? min(velocity, most.yz) : -min(-velocity, most.xx);
}

// The columns are read here, to the right and below, as the speeds are those through the sides between them.
float4 ApplyForce(PixelInput input) : SV_Target0
{
    const float kDepthSteps = 32767.0;
    const float2 at = input.texcoord0.xy;
    const float3 height = float3(Arranged(heights.Sample(secondSampler_point, at), 1).x,
                                 Arranged(heights.Sample(secondSampler_point, at, int2(1, 0)), 1).x,
                                 Arranged(heights.Sample(secondSampler_point, at, int2(0, 1)), 1).x);
    const float2 groundAt = Snapped(at * c[35].xy + c[35].zw, 16384.0);
    const float2 groundRight = groundAt + c[36].xy;
    const float2 groundBelow = groundRight + c[37].xy;
    const float3 bottom = float3(Arranged(ground.Sample(firstSampler_linear, groundAt), 0).x,
                                 Arranged(ground.Sample(firstSampler_linear, groundRight), 0).x,
                                 Arranged(ground.Sample(firstSampler_linear, groundBelow), 0).x);

    const float3 wholeDepth = trunc((height - bottom) * kDepthSteps + 0.5) / kDepthSteps;
    const float3 depth = max(wholeDepth * heightCoding.x, 0.0);
    const float phase = frac(dot(groundBelow, wave.xy) + wave.z);
    const float push = sin(phase * 2.0 * kPi - kPi) * min(depth.x, mostWaveDepth) * wave.w;

    float2 velocity = (height.yz - height.x) * heightCoding.x * slopeScale + Dragged(at);
    velocity += push * wave.xy;
    return Tested(Encoded(HeldByDepth(velocity, depth)));
}

// The same for the larger and coarser water, whose waves are two bumps instead of a sine and end on the shore.
float4 CoarseApplyForce(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    float3 height = float3(Arranged(heights.Sample(secondSampler, at), 1).x,
                           Arranged(heights.Sample(secondSampler, at, int2(1, 0)), 1).x,
                           Arranged(heights.Sample(secondSampler, at, int2(0, 1)), 1).x);
    float3 bottom = float3(Arranged(ground.Sample(firstSampler, at), 0).x,
                           Arranged(ground.Sample(firstSampler, at, int2(1, 0)), 0).x,
                           Arranged(ground.Sample(firstSampler, at, int2(0, 1)), 0).x);
    height = height * heightCoding.x + heightCoding.y;
    bottom = bottom * heightCoding.x + heightCoding.y;

    const float3 depth = max(height - bottom, 0.0);
    const float phase = frac(dot(at, wave.xy) + wave.z);
    const float fromTop = frac(phase * 2.0) * 2.0 - 1.0;
    const float bump = exp(-5.0 * fromTop * fromTop);
    const float shore = saturate(depth.x * 0.1);
    const float push = (phase > 0.5 ? bump : -bump) * min(depth.x, mostWaveDepth) * shore * wave.w;

    float2 velocity = (height.yz - height.x) * slopeScale + Dragged(at);
    velocity += push * wave.xy;
    return Tested(Encoded(HeldByDepth(velocity, depth)));
}

// The game's copy of this one takes the heights of the ground and of what flows on it times zero.
// Without a depth nothing may flow, whatever the four other textures say.
float4 GroundApplyForce(PixelInput input) : SV_Target0
{
    return Tested(float4(0.0, 0.0, 1.0, 1.0));
}

// ---- Between the fine water and the coarse one around it.

// The average of four places around the middle of what becomes one texel.
float2 AverageAround(float2 at)
{
    return (Arranged(columns.Sample(firstSampler_linear, at, int2(-5, -5)), 0).xy +
            Arranged(columns.Sample(firstSampler_linear, at, int2(5, -5)), 0).xy +
            Arranged(columns.Sample(firstSampler_linear, at, int2(5, 5)), 0).xy +
            Arranged(columns.Sample(firstSampler_linear, at, int2(-5, 5)), 0).xy) * 0.25;
}

float4 VelocityFineToCoarse(PixelInput input) : SV_Target0
{
    return Tested(Encoded(AverageAround(input.texcoord0.xy)));
}

float4 HeightFineToCoarse(PixelInput input) : SV_Target0
{
    const float height = AverageAround(Snapped(input.texcoord0.xy, 1024.0)).x;
    return Tested(float4(height, 0.0, 0.0, 1.0));
}

float4 VelocityCoarseToFine(PixelInput input) : SV_Target0
{
    const float4 toCoarse = c[32];
    const float2 at = Snapped(input.texcoord0.xy * toCoarse.xy + toCoarse.zw, 32767.0);
    return Tested(Encoded(Arranged(velocities.Sample(firstSampler_linear, at), 0).xy));
}

float4 HeightCoarseToFine(PixelInput input) : SV_Target0
{
    const float4 toCoarse = c[33];
    const float2 at = Snapped(input.texcoord0.xy * toCoarse.xy + toCoarse.zw, 16384.0);
    return Tested(float4(Arranged(columns.Sample(firstSampler_linear, at), 0).x, 0.0, 1.0, 1.0));
}
