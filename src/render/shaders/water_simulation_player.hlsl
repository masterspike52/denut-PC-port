#include "pixel.hlsli"

// The passes of the water that the player pushes around, which src/game/water_surface.cpp draws one after another.
// The state's x is the density, y what it was before the last step, and zw the velocity.

Texture2D<float4> state : register(t0);
Texture2D<float4> advectedVelocity : register(t0);
Texture2D<float4> velocity : register(t1);
Texture2D<float4> changedState : register(t1);
SamplerState firstSampler : register(s0);
SamplerState secondSampler : register(s1);

// Advection.
static float cellsPerStep = c[254].x; // how far a velocity of one goes
static float texel = c[254].y;
static float edgeValue = c[254].z;
static float textureSize = c[254].w;
static float2 innerSize = c[252].xy; // 1 / the cells without the outermost ones, and how many they are

// Diffusion.
static float edgeDensity = c[251].x;
static float neighbourWeight = c[252].x;
static float allWeight = c[252].y;
static float2 movedShares = c[252].zw; // whether the neighbours and the source are still where they were
static float4 moved = c[253];          // how far the simulation has moved, and the same negated

// The player.
static float4 evictionToWorld = c[253];
static float2 evictionCorner = c[254].xy;
static float evictionDensity = c[254].z;
static float evictionRadiusSquared = c[254].w;
static float3 player = c[252].xyz;
static float evictionRadius = c[252].w;
static float3 playerBefore = c[251].xyz;
static float2 evictionEdges = c[250].xy;
static float evictionScale = c[250].z;
static float evictionStrength = c[250].w;
static float4 evictionMoved = c[249];

float4 StateAt(float2 at)
{
    return Arranged(state.Sample(firstSampler, at), 0);
}

float4 ChangedStateAt(float2 at)
{
    return Arranged(changedState.Sample(secondSampler, at), 1);
}

// How far a place is from the texture's edges, less the outermost texels: none of the four is negative inside.
float4 FromEdges(float2 at, float2 edges)
{
    return float4(at, -at) + edges.xxyy;
}

// Whether a place is inside now and was before the simulation moved along with the player.
bool StaysInside(float4 fromEdges, float4 movedBy)
{
    return all(fromEdges >= 0.0) && all(fromEdges - movedBy >= 0.0);
}

float4 CorrectDensity(PixelInput input) : SV_Target0
{
    const float offset = c[254].x;
    const float strength = c[254].y;
    float4 cell = StateAt(input.texcoord0.xy);
    cell.xy *= strength;
    cell.x += offset;
    return Tested(cell);
}

float2 VelocityBetween(float4 at00, float4 at01, float4 at10, float4 at11, float2 share)
{
    return lerp(lerp(at00.zw, at01.zw, share.y), lerp(at10.zw, at11.zw, share.y), share.x);
}

// The velocity comes from where it was a step ago.
float4 AdvectVelocity(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    const float2 cell = floor(at * textureSize);
    const float2 from = cell - StateAt(at).zw * cellsPerStep - 0.5;
    const float2 inside = saturate(from * innerSize.x) * innerSize.y + 0.5;
    const float2 corner = floor(inside);
    const float2 cornerAt = corner * texel;
    const float2 result = VelocityBetween(StateAt(cornerAt),
                                          Arranged(state.Sample(firstSampler, cornerAt, int2(0, 1)), 0),
                                          Arranged(state.Sample(firstSampler, cornerAt, int2(1, 0)), 0),
                                          Arranged(state.Sample(firstSampler, cornerAt, int2(1, 1)), 0),
                                          inside - corner);
    const bool isInside = all(FromEdges(at, c[253].yz) >= 0.0);
    return Tested(isInside ? result.xyyy : edgeValue);
}

// Every cell around gives this one the share of its density that lands here.
float4 AdvectDensity(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    float4 cell = StateAt(at);
    float density = 0.0;
    [unroll]
    for (int x = -1; x <= 1; ++x)
    {
        [unroll]
        for (int y = -1; y <= 1; ++y)
        {
            const float2 step = float2(x, y);
            const float2 neighbour = at + step * texel;
            const float2 speed = Arranged(velocity.Sample(secondSampler, neighbour), 1).xy;
            const float2 share = saturate(1.0 - abs(speed * cellsPerStep + step));
            density += StateAt(neighbour).y * share.x * share.y;
        }
    }
    const bool isInside = all(FromEdges(at, c[253].yz) >= 0.0);
    cell.x = isInside ? density : edgeValue;
    return Tested(cell);
}

// Water that the player has just come into moves away, faster the nearer it is.
float4 Evict(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    float4 cell = StateAt(at);
    if (StaysInside(FromEdges(at, evictionEdges), evictionMoved))
    {
        const float2 share = at * evictionScale;
        const float2 world = share * evictionToWorld.xy + share * evictionToWorld.zw + evictionCorner;
        const float2 away = world - player.xz;
        const float3 awayBefore = float3(world.x, player.y, world.y) - playerBefore;
        const float distanceSquared = dot(away, away);
        const bool isIn = distanceSquared != 0.0 && distanceSquared < evictionRadiusSquared;
        if (isIn && dot(awayBefore, awayBefore) >= evictionRadiusSquared)
        {
            cell.y += evictionDensity;
            cell.zw += normalize(away) * (evictionRadius - length(away)) * evictionStrength * cell.y;
        }
    }
    return Tested(cell);
}

// Towards the middle density near the edges.
float4 Attenuate(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    const float2 fromMiddle = floor(at * c[254].x) * c[253].x - 0.5;
    const float amount = saturate(length(fromMiddle) * c[254].y - c[254].z);
    float4 cell = StateAt(at);
    cell.x = lerp(cell.x, c[254].w, amount);
    return Tested(cell);
}

float4 DiffuseDensity(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    const float2 neighbours = at - moved.xy * movedShares.x;
    const float2 source = at - moved.xy * movedShares.y;
    const float sum = Arranged(state.Sample(firstSampler, neighbours, int2(-1, 0)), 0).y +
                      Arranged(state.Sample(firstSampler, neighbours, int2(1, 0)), 0).y +
                      Arranged(state.Sample(firstSampler, neighbours, int2(0, -1)), 0).y +
                      Arranged(state.Sample(firstSampler, neighbours, int2(0, 1)), 0).y;
    const float sourceDensity = StateAt(source).x;
    const bool isInside = StaysInside(FromEdges(at, c[254].yz), moved);
    float4 cell = StateAt(at);
    cell.y = (sum * neighbourWeight + (isInside ? sourceDensity : edgeDensity)) * allWeight;
    return Tested(cell);
}

// One component of the velocity a pass.
float4 DiffuseVelocity(PixelInput input) : SV_Target0
{
    const bool isFirst = Switch(128);
    const float2 at = input.texcoord0.xy;
    const float2 neighbours = at - moved.xy * movedShares.x;
    const float2 source = at - moved.xy * movedShares.y;
    const float2 sum = Arranged(changedState.Sample(secondSampler, neighbours, int2(-1, 0)), 1).zw +
                       Arranged(changedState.Sample(secondSampler, neighbours, int2(1, 0)), 1).zw +
                       Arranged(changedState.Sample(secondSampler, neighbours, int2(0, -1)), 1).zw +
                       Arranged(changedState.Sample(secondSampler, neighbours, int2(0, 1)), 1).zw;
    const float2 sourceVelocity = Arranged(advectedVelocity.Sample(firstSampler, source), 0).xy;
    const bool isInside = StaysInside(FromEdges(at, c[254].yz), moved);
    const float2 diffused = isInside ? (sum * neighbourWeight + sourceVelocity) * allWeight : c[251].x;
    float4 cell = ChangedStateAt(at);
    if (isFirst)
        cell.z = diffused.x;
    else
        cell.w = diffused.y;
    return Tested(cell);
}

// What the water's surface is drawn with: the density taken as its height.
float4 MakeNormals(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    const float height = StateAt(at).x;
    const float right = Arranged(state.Sample(firstSampler, at, int2(1, 0)), 0).x;
    const float below = Arranged(state.Sample(firstSampler, at, int2(0, 1)), 0).x;
    const float3 normal = normalize(float3(height - right, c[254].x, height - below));
    return Tested(saturate(normal.xzzz * 0.5 + 0.5));
}

// The state for the next step: the density twice and the new velocity.
float4 CopyState(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    const float density = ChangedStateAt(at).x;
    return Tested(float4(density, density, Arranged(advectedVelocity.Sample(firstSampler, at), 0).xy));
}

float4 AverageDensity(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    const float sum = StateAt(at).x + Arranged(state.Sample(firstSampler, at, int2(1, 0)), 0).x +
                      Arranged(state.Sample(firstSampler, at, int2(0, 1)), 0).x +
                      Arranged(state.Sample(firstSampler, at, int2(1, 1)), 0).x;
    return Tested(sum * 0.25);
}
