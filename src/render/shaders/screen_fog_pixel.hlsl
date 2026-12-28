#include "screen_pixel.hlsli"
#include "stencil.hlsli"

// The fog over the finished scene, in the air and in water. FxFog in fx_fog.cpp draws it.

Texture2D<float4> depths : register(t0);
Texture2D<float4> stencils : register(t1);
Texture2D<float4> drifts : register(t1); // for AnimatedFog
Texture2D<float4> scene : register(t2);
Texture2D<float4> ripples : register(t3);
Texture3D<float4> caustics : register(t4);
Texture2DMS<float4> sampledDepths : register(t0); // these for what's read before it's copied to the textures
Texture2DMS<uint2> sampledStencils : register(t1);
Texture2DMS<float4> sampledScene : register(t2);
SamplerState depthSampler_point : register(s0);
SamplerState stencilSampler_point : register(s1);
SamplerState driftSampler : register(s1);
SamplerState sceneSampler_linear : register(s2);
SamplerState rippleSampler_linear : register(s3);
SamplerState causticsSampler_linear_volumelinear : register(s4);

// Each fog has its colour, then in x how much of it and in z how much greyness, then a scale and an offset of the depth
// for both. In water the first is the water's.
static const uint kFog = 224;
static const uint kFogAboveWater = 227; // only at the surface
static float3 fogColour = c[224].xyz;
static float4 fogAmounts = c[225];

static const float3 kGrey = float3(0.3, 0.59, 0.11);

struct FogOutput
{
    float4 colour : SV_Target0;
    float depth : SV_Depth;
};

float3 Fogged(float3 colour, float grey, float depth, uint fog)
{
    const float2 shares = saturate(depth * c[fog + 2].xz + c[fog + 2].yw) * c[fog + 1].xz;
    return lerp(lerp(colour, grey, shares.y), c[fog].xyz, shares.x);
}

// ---- Only the fog, to be blended over the scene.

float FogShare(float depth)
{
    return saturate(1.0 - depth * fogAmounts.y) * fogAmounts.x;
}

FogOutput Fog(PixelInput input)
{
    FogOutput output;
    output.depth = TexelAt(depths, depthSampler_point, 0, input.texcoord0.xy).x;
    output.colour = Tested(float4(fogColour, FogShare(output.depth)));
    return output;
}

// Thicker and thinner patches of it drift through the world.
FogOutput AnimatedFog(PixelInput input)
{
    const float4 projection = c[192];
    const float2 scales = c[193].xy;
    const float2 drift = c[193].zw;
    const uint viewToWorld = 194;

    const float depth = TexelAt(depths, depthSampler_point, 0, input.texcoord0.xy).x;
    const float3 view = ViewPlace(input.texcoord0.zw, ViewDepth(depth, projection), projection, scales);
    const float3 world = mul(Rows3(viewToWorld), float4(view, 1.0));
    const float2 patch = float2(world.x, world.y + world.z) * 0.001 + drift;
    const float thickness = Arranged(drifts.Sample(driftSampler, patch), 1).x * 0.4 + 0.6;

    FogOutput output;
    output.colour = Tested(float4(fogColour, FogShare(depth) * thickness));
    output.depth = depth + 0.00015;
    return output;
}

// ---- The scene in the fog, which takes the colours away too.

FogOutput InFog(float4 seen, float depth, uint fog)
{
    FogOutput output;
    output.depth = depth;
    output.colour = float4(Fogged(seen.xyz, dot(seen.xyz, kGrey), depth, fog), seen.w);
    return output;
}

FogOutput FoggedScene(float2 coordinates, uint fog)
{
    return InFog(TexelAt(scene, sceneSampler_linear, 2, coordinates),
                 TexelAt(depths, depthSampler_point, 0, coordinates).w, fog);
}

FogOutput FogDesaturated(PixelInput input)
{
    FogOutput output = FoggedScene(input.texcoord0.xy, kFog);
    output.colour = Tested(output.colour);
    return output;
}

// What the sky marks in the stencil stays as it is.
FogOutput FogDesaturatedUnmarked(PixelInput input)
{
    float2 size;
    stencils.GetDimensions(size.x, size.y);
    const float stencil = Arranged(stencils.Sample(stencilSampler_point, input.position.xy / size), 1).z;
    const float4 seen = TexelAt(scene, sceneSampler_linear, 2, input.texcoord0.xy);
    FogOutput output = FoggedScene(input.texcoord0.xy, kFog);
    output.colour = Tested(HasBit(stencil, 1.0) ? seen : output.colour);
    return output;
}

// The scene's colour is the average of its samples, and its depth and stencil are the first's.
FogOutput FogOfSamples(float2 coordinates, bool leavesMarked)
{
    uint3 size;
    sampledScene.GetDimensions(size.x, size.y, size.z);
    const int2 place = int2(round(coordinates * float2(size.xy)));
    float4 seen = sampledScene.Load(place, 0) + sampledScene.Load(place, 1);
    for (uint i = 2; i < size.z; ++i)
        seen += sampledScene.Load(place, i);
    seen /= float(size.z);

    FogOutput output = InFog(seen, sampledDepths.Load(place, 0).x, kFog);
    if (leavesMarked && (sampledStencils.Load(place, 0).STENCIL & 1) != 0)
        output.colour = seen;
    output.colour = Tested(output.colour);
    return output;
}

FogOutput FogDesaturatedOfSamples(PixelInput input)
{
    return FogOfSamples(input.texcoord0.xy, false);
}

FogOutput FogDesaturatedUnmarkedOfSamples(PixelInput input)
{
    return FogOfSamples(input.texcoord0.xy, true);
}

// ---- In water: the view ripples, and light dances on what's near.

static float4 rippleTurn = c[192]; // two rows
static float2 rippleOffset = c[193].xy;
static float4 waterProjection = c[194];
static float2 waterScales = c[195].xy;
static float causticsTime = c[195].z;
static float waterHeight = c[195].w;
static const uint kViewToWorld = 196;
static float4 sceneEdges = c[199]; // the viewport's part of the scene
static float3 causticsColour = c[200].xyz;
static float surfaceLevel = c[200].w;
static float4 sceneToViewport = c[201]; // a scale, and an offset

float3 WorldPlace(float2 coordinates, float viewDepth)
{
    const float2 onScreen = coordinates * float2(2.0, -2.0) + float2(-1.0, 1.0);
    return mul(Rows3(kViewToWorld), float4(ViewPlace(onScreen, viewDepth, waterProjection, waterScales), 1.0));
}

float3 Caustics(float2 coordinates, float depth)
{
    const float viewDepth = ViewDepth(depth, waterProjection);
    const float before = TexelAt(depths, depthSampler_point, 0, coordinates, -1.0).z;
    const float after = TexelAt(depths, depthSampler_point, 0, coordinates, 1.0).z;
    const float stencil = TexelAt(stencils, stencilSampler_point, 1, coordinates).z;
    const float3 world = WorldPlace(coordinates, viewDepth);
    const float3 where = float3(world.xz * 0.1, causticsTime);
    const float light = Arranged(caustics.Sample(causticsSampler_linear_volumelinear, where), 4).y;

    // All of it up to 10 away, and nothing from 20 on. The depths around soften the edges.
    const float3 around = float3(viewDepth, ViewDepth(before, waterProjection), ViewDepth(after, waterProjection));
    const float3 near = saturate((around + 20.0) * 0.1);
    if (near.x == 0.0 || HasBit(stencil, 64.0))
        return 0.0;
    return causticsColour * (light * dot(near, 1.0 / 3.0) * saturate((waterHeight - world.y) * 0.125));
}

FogOutput SceneInWater(float2 coordinates)
{
    const float2 turned = float2(dot(coordinates, rippleTurn.xy), dot(coordinates, rippleTurn.zw)) + rippleOffset;
    const float2 ripple = Arranged(ripples.Sample(rippleSampler_linear, turned), 3).xy * 2.0 - 1.0;
    const float2 bent = min(max(coordinates + ripple * 0.045, sceneEdges.xy), sceneEdges.zw);

    const float4 seen = TexelAt(scene, sceneSampler_linear, 2, bent);
    FogOutput output;
    output.depth = TexelAt(depths, depthSampler_point, 0, bent).w;
    const float3 lit = seen.xyz + Caustics(bent, output.depth);
    output.colour = float4(Fogged(lit, dot(seen.xyz, kGrey), output.depth, kFog), seen.w);
    return output;
}

FogOutput FogInWater(PixelInput input)
{
    FogOutput output = SceneInWater(input.texcoord0.xy);
    output.colour = Tested(output.colour);
    return output;
}

// The eye is at the surface, so what's above it is in the air's fog.
FogOutput FogAtWaterSurface(PixelInput input)
{
    const float2 coordinates = input.texcoord0.xy;
    const float depth = TexelAt(depths, depthSampler_point, 0, coordinates).w;
    const float2 inViewport = coordinates * sceneToViewport.xy + sceneToViewport.zw;
    const float height = WorldPlace(inViewport, ViewDepth(depth, waterProjection)).y;

    const FogOutput above = FoggedScene(coordinates, kFogAboveWater);
    FogOutput output = SceneInWater(coordinates);
    if (height > surfaceLevel)
        output = above;
    output.colour = Tested(output.colour);
    return output;
}
