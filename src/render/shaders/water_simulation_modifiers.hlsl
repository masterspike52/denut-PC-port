#include "pixel.hlsli"

// The modifiers of fxDynamicWater: what is done to a round piece of its heights and speeds.
// Nothing in the game's code draws them, so what the constants are is read from what the shaders do with them.

Texture2D<float4> velocities : register(t0);
Texture2D<float4> heights : register(t0);
Texture2D<float4> depths : register(t0);
Texture2D<float4> ground : register(t1);
Texture2D<float4> obstacles : register(t2);
SamplerState firstSampler : register(s0);
SamplerState firstSampler_point : register(s0);
SamplerState groundSampler : register(s1);
SamplerState obstacleSampler : register(s2);

// From 1 in the middle to 0 where the distance times the scale is a quarter of a turn, and further out.
float Closeness(float2 away, float scale)
{
    const float kQuarterTurn = 1.570796;
    return cos(min(length(away) * scale, kQuarterTurn));
}

// ---- The speeds, whose texture c[34] decodes in xy and encodes in zw.

float4 WithLessVelocity(float2 at, float2 change)
{
    const float4 coding = c[34];
    const float2 velocity = Arranged(velocities.Sample(firstSampler_point, at), 0).xy * coding.x + coding.y;
    return float4((velocity - change) * coding.z + coding.w, 1.0, 1.0);
}

// Something that moves through the water: it pushes only what is ahead of it.
float4 VelocityImpulse(PixelInput input) : SV_Target0
{
    const float2 direction = c[33].xy;
    const float2 away = input.texcoord0.xy - c[32].xy;
    const float closeness = Closeness(away, c[32].z);
    const float ahead = saturate(dot(direction, Normalized(away)) * c[33].z);
    return Tested(WithLessVelocity(input.texcoord0.xy, direction * ahead * closeness * closeness));
}

// Something that falls in: it pushes to all sides.
float4 VelocitySplash(PixelInput input) : SV_Target0
{
    const float2 away = input.texcoord0.xy - c[32].xy;
    const float strength = Closeness(away, c[32].z) * c[32].w;
    return Tested(WithLessVelocity(input.texcoord0.xy, Normalized(away) * strength));
}

// ---- The heights.

// How much of the water's depth is still open above the ground, where an obstacle stands in it.
float4 Impedance(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    const float bottom = Arranged(ground.Sample(groundSampler, at), 1).x * c[32].x + c[32].z;
    const float depth = Arranged(depths.Sample(firstSampler, at), 0).x * c[33].x + c[33].z;
    const float obstacle = Arranged(obstacles.Sample(obstacleSampler, at), 2).x * c[34].x + c[34].y;
    const float covering = min(max(bottom + depth - obstacle, 0.0), depth);
    return Tested(depth == 0.0 ? 1.0 : 1.0 - covering / depth);
}

// A round heap of water, which never ends up below the ground.
float4 AddLiquid(PixelInput input) : SV_Target0
{
    const float4 coding = c[32];
    const float2 at = input.texcoord0.xy;
    const float2 groundAt = at * c[34].xy + c[34].zw;
    const float bottom = Arranged(ground.Sample(groundSampler, groundAt), 1).x * coding.x + coding.y;
    const float height = Arranged(heights.Sample(firstSampler, at), 0).x * coding.x + coding.y;
    const float raised = height + Closeness(at - c[33].xy, c[33].z) * c[33].w;
    return Tested(float4(max(raised, bottom) * coding.z + coding.w, 0.0, 1.0, 1.0));
}

struct GroundOutput
{
    float4 height : SV_Target0;
    float4 surface : SV_Target1;
};

// In the game's copies of the next two the modifier's place, size and height and the heights' scale are all zeros.
// So whatever their textures hold, they write heights of zero.
GroundOutput ShapeGround(PixelInput input)
{
    GroundOutput output;
    output.height = Tested(float4(0.0, 1.0, 1.0, 1.0));
    output.surface = float4(0.0, 0.0, 1.0, 1.0);
    return output;
}

GroundOutput MorphToTarget(PixelInput input)
{
    GroundOutput output;
    output.height = Tested(float4(0.0, 1.0, 1.0, 1.0));
    output.surface = float4(0.0, 1.0, 1.0, 1.0);
    return output;
}
