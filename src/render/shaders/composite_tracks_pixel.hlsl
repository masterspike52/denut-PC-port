#include "composite.hlsli"
#include "samples.hlsli"

// The tracks that wheels leave: the frame's ground again, seen through a height map that is followed into the ground.

Texture2D<float4> normalMap : register(t1);
Texture2D<float4> heightMap : register(t2); // the height in x, how much of the track there is in z
Texture2D<float4> scene : register(t3);
Texture2D<float4> sceneDepth : register(t5); // as a colour
SamplerState normalMapSampler_linear : register(s1);
SamplerState heightMapSampler : register(s2);
SamplerState sceneSampler_linear : register(s3);
SamplerState heightMapSampler_linear_t2 : register(s4);
SamplerState sceneDepthSampler_point : register(s5);
Texture2DMS<float4> sampledScene : register(t3); // these for what's read before it's copied to the textures
Texture2DMS<uint2> sampledStencil : register(t5);

static float3 eye = c[199].xyz;
static float4 toScreenX = c[200];
static float4 toScreenY = c[201];
static float4 toScreenW = c[203];
static float2 perLength = c[204].xy; // one over the piece's length and width
static float2 pieceSize = c[205].yz;
static float4 viewportShare = c[206]; // its size and corner on the screen

static const uint kMostSteps = 32;

struct Ground
{
    float3 origin; // where the texture's coordinates are 0
    float3 along;
    float3 across;
};

float HeightAt(float2 place, float2 right, float2 down)
{
    return Arranged(heightMap.SampleGrad(heightMapSampler_linear_t2, place, right, down), 2).x;
}

// Follows the look from the surface down, a step at a time, to where it meets the height map.
float2 FollowedPlace(float2 start, float height, float3 look)
{
    const float detail = max(heightMap.CalculateLevelOfDetailUnclamped(heightMapSampler, start), 0.0);
    const float steps = floor(30.0 / (1.0 + detail * 0.5)) + 2.0;
    const float share = 1.0 / steps;
    const float3 step = look * share * rsqrt(dot(look.xy, look.xy));
    float2 place = start;
    float2 next = start + step.xy;
    float ray = 1.0;
    float rayBefore = 1.0;
    float nextHeight = height;
    bool isAbove = height < 1.0;
    if (!isAbove)
        return start;

    [unroll]
    for (uint i = 1; i <= kMostSteps; ++i)
    {
        const float2 right = ddx(next);
        const float2 down = ddy(next);
        if (isAbove)
        {
            if (i > 1)
                height = nextHeight;
            nextHeight = HeightAt(next, right, down);
            rayBefore = ray;
            ray += step.z;
            isAbove = ray > nextHeight && float(i) < steps;
            if (isAbove)
            {
                place = next;
                next += step.xy;
            }
        }
    }
    const float met = (height - rayBefore) / (ray - rayBefore - (nextHeight - height));
    return place + step.xy * (met < 0.0 ? 1.0 : met);
}

float2 OnScreen(Ground ground, float2 place)
{
    const float2 reach = place * pieceSize;
    const float4 world = float4(ground.origin + ground.along * reach.x - ground.across * reach.y, 1.0);
    const float2 seen = float2(dot(world, toScreenX), dot(world, toScreenY)) / dot(world, toScreenW);
    return (seen * float2(0.5, -0.5) + 0.5) * viewportShare.xy + viewportShare.zw;
}

// Whether the stencil has the bit 2 or the bit 64, which a colour has as a fraction.
bool IsMarked(float2 place, float2 texelsAway, bool ofSamples)
{
    if (ofSamples)
        return (StencilAt(sampledStencil, place, texelsAway) & 66) != 0;
    const float2 texel = place + (texelsAway + 0.5) / SizeOf(sceneDepth);
    const float stencil = Arranged(sceneDepth.Sample(sceneDepthSampler_point, texel), 5).z;
    return any(frac(stencil * float2(2.0, 64.0)) > 0.5);
}

float3 SceneAt(float2 place, bool ofSamples)
{
    if (ofSamples)
        return SmoothAverageAt(sampledScene, place).xyz;
    return Arranged(scene.Sample(sceneSampler_linear, place + 0.5 / SizeOf(scene)), 3).xyz;
}

float4 Track(PixelInput input, bool ofSamples)
{
    static const float3 kLight = float3(2.0, 2.0, 1.0) / 3.0;
    const float2 start = float2(input.tangent0.w, input.binormal0.w);
    const float opacity = input.texcoord0.w;
    const float3 normal = normalize(input.normal0.xyz);
    Ground ground;
    ground.along = normalize(input.tangent0.xyz);
    ground.across = normalize(input.binormal0.xyz);
    ground.origin = input.texcoord0.xyz - ground.along * start.x * pieceSize.x + ground.across * start.y * pieceSize.y;

    const float3 look = normalize(input.texcoord0.xyz - eye);
    const float perDepth = 1.0 / input.normal0.w;
    const float3 lookIn = float3(dot(look, ground.along) * perLength.x, -dot(look, ground.across) * perLength.y,
                                 dot(look, normal) * perDepth);
    const float height = Arranged(heightMap.Sample(heightMapSampler_linear_t2, start), 2).x;
    const float2 place = FollowedPlace(start, height, lookIn);

    // Of the followed place and the piece's own the frame is read where the stencil says that it's ground.
    const float2 followed = OnScreen(ground, place);
    const bool useOwn = !IsMarked(followed, float2(0.0, -2.0), ofSamples);
    const bool useFollowed = IsMarked(followed, float2(0.0, -1.0), ofSamples);
    const float3 own = SceneAt(OnScreen(ground, start), ofSamples);
    const float3 moved = SceneAt(followed, ofSamples);
    float3 colour = (useOwn ? own : 0.0) + (useFollowed ? moved : 0.0);
    if (useOwn && useFollowed)
        colour *= 0.5;

    const float4 track = Arranged(heightMap.Sample(heightMapSampler_linear_t2, place), 2);
    const float3 bump = normalize(Arranged(normalMap.Sample(normalMapSampler_linear, place), 1).xyz * 2.0 - 1.0);
    const float3 facing = bump.x * ground.along + bump.y * ground.across + bump.z * normal;
    const float lit = saturate(saturate(track.x * 0.5 + 0.5) + saturate(dot(facing, kLight)));
    return Tested(float4(colour * lerp(1.0, lit, opacity), track.z));
}

float4 WheelTrack(PixelInput input) : SV_Target0
{
    return Track(input, false);
}

float4 WheelTrackOfSamples(PixelInput input) : SV_Target0
{
    return Track(input, true);
}
