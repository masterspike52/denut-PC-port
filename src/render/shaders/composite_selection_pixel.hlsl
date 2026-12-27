#include "composite.hlsli"

// SelectEffect: the silhouette of what's selected, the glow around it, and how both go over the frame.

static float4 colour = c[0]; // the outline's, or in its w how dark the frame gets

// ---- Making the silhouette and its outline.

Texture2D<float4> source : register(t0);
SamplerState sourceSampler : register(s0);
SamplerState sourceSampler_point : register(s0);
SamplerState sourceSampler_linear : register(s0);

float CoveredAt(int2 pixel)
{
    const int2 last = int2(SizeOf(source)) - 1;
    return Arranged(source.Load(int3(clamp(pixel, 0, last), 0)), 0).x > 0.0 ? 1.0 : 0.0;
}

// With c0's x set the edges are smooth: how much of the pixel's surroundings is covered, the nearest counting most.
float4 DepthToSilhouette(PixelInput input) : SV_Target0
{
    static const float kShares[3] = {0.25, 0.5, 0.25};
    const int2 pixel = int2(input.position.xy);
    if (colour.x == 0.0)
        return Tested(CoveredAt(pixel));
    float covered = 0.0;
    [unroll]
    for (int y = 0; y < 3; ++y)
    {
        [unroll]
        for (int x = 0; x < 3; ++x)
            covered += CoveredAt(pixel + int2(x, y) - 1) * kShares[x] * kShares[y];
    }
    return Tested(covered);
}

// White along the silhouette's edge, black in it and off it.
float4 SelectEdgeDetect(PixelInput input) : SV_Target0
{
    static const int2 kCorners[4] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
    static const float2 kSides[4] = {{-1.5, 0.0}, {0.0, 1.5}, {1.5, 0.0}, {0.0, -1.5}};
    const float2 place = input.texcoord0.xy;
    const float2 texel = 1.0 / SizeOf(source);
    float covered = 0.0;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        covered += Arranged(source.Sample(sourceSampler_point, place, kCorners[i]), 0).x;
        covered += Arranged(source.Sample(sourceSampler_point, place + kSides[i] * texel), 0).x;
    }
    const bool isEdge = covered != 0.0 && covered <= 7.5;
    return Tested(float4((isEdge ? 1.0 : 0.0).xxx, 1.0));
}

float4 SelectBlurCombine(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float4 corners = float4(Arranged(source.Sample(sourceSampler_linear, place, int2(-1, -1)), 0).x,
                                  Arranged(source.Sample(sourceSampler_linear, place, int2(1, -1)), 0).x,
                                  Arranged(source.Sample(sourceSampler_linear, place, int2(1, 1)), 0).x,
                                  Arranged(source.Sample(sourceSampler_linear, place, int2(-1, 1)), 0).x);
    return Tested(float4(colour.xyz, dot(corners, 0.25)));
}

// The outline of a vehicle that's shown where it would go: how much opposite neighbours differ.
float4 SelectQuickFix(PixelInput input) : SV_Target0
{
    static const float2 kAcross[4] = {{1.5, 0.0}, {1.5, 1.5}, {0.0, 1.5}, {-1.5, 1.5}};
    const float2 texel = 1.0 / SizeOf(source);
    float most = 0.0;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const float2 reach = kAcross[i] * texel;
        const float2 one = Arranged(source.Sample(sourceSampler_point, input.texcoord0.xy + reach), 0).xw;
        const float2 other = Arranged(source.Sample(sourceSampler_point, input.texcoord0.xy - reach), 0).xw;
        const float2 difference = abs(one - other);
        most = max(most, max(difference.x, difference.y));
    }
    return Tested(float4(colour.xyz, colour.w * most));
}

// ---- Adding outlines up.

Texture2D<float4> outlines[4] : register(t0);
SamplerState outlineSamplers[4] : register(s0);

float4 OutlineAt(uint index, float2 place)
{
    return Arranged(outlines[index].Sample(outlineSamplers[index], place), index);
}

// A second outline in its own colour over the one from before.
float4 SelectCombine(PixelInput input) : SV_Target0
{
    const float added = OutlineAt(0, input.texcoord0.xy).x;
    const float4 before = OutlineAt(1, input.texcoord0.xy);
    return Tested(float4(added > 0.0 ? colour.xyz : before.xyz, added + before.w));
}

// The four sizes of the blurred silhouette make one glow.
float4 SelectCombineFirstTime(PixelInput input) : SV_Target0
{
    float glow = 0.0;
    [unroll]
    for (uint i = 0; i < 4; ++i)
        glow += OutlineAt(i, input.texcoord0.xy).x;
    return Tested(float4(colour.xyz, glow));
}

// ---- Over the frame.

Texture2D<float4> silhouette : register(t0);
Texture2D<float4> sceneDepth : register(t1); // as a colour
Texture2D<float4> outline : register(t2);
Texture2D<float4> radial : register(t3);
Texture2D<float4> perturbation : register(t4);
SamplerState silhouetteSampler : register(s0);
SamplerState sceneDepthSampler_point : register(s1);
SamplerState outlineSampler : register(s2);
SamplerState radialSampler : register(s3);
SamplerState perturbationSampler_linear : register(s4);

static float4 rippleReach = c[1]; // in pixels of the screen, then in the silhouette's coordinates
static float4 rippleTurn = c[2];  // the perturbation's rows and its offsets
static float2 rippleOffset = c[3].xy;

bool IsClearAt(float2 pixel)
{
    return IsKeptClear(Arranged(sceneDepth.Sample(sceneDepthSampler_point, pixel / SizeOf(sceneDepth)), 1).z);
}

// How far water moves what's seen through it, from -1 to 1.
float2 Ripple(float2 place)
{
    const float2 turned = place.x * rippleTurn.xz + (place.y * rippleTurn.yw + rippleOffset);
    return Arranged(perturbation.Sample(perturbationSampler_linear, turned), 4).xy * 2.0 - 1.0;
}

// Where the ripple takes a pixel, whose own texel starts at its whole number.
float2 Rippled(float2 pixel, float2 ripple)
{
    return floor(pixel) + ripple * rippleReach.xy;
}

float4 Darkening(float2 place, float2 pixel)
{
    const float covered = Arranged(silhouette.Sample(silhouetteSampler, place), 0).x;
    return IsClearAt(pixel) ? 0.0 : float4(0.0, 0.0, 0.0, colour.w * covered);
}

float4 SelectOverlayDarkening(PixelInput input) : SV_Target0
{
    return Tested(Darkening(input.texcoord0.xy, input.position.xy));
}

float4 SelectOverlayDarkeningUnderwater(PixelInput input) : SV_Target0
{
    const float2 ripple = Ripple(input.texcoord1.xy);
    return Tested(Darkening(input.texcoord0.xy + ripple * rippleReach.zw, Rippled(input.position.xy, ripple)));
}

// The outline off the silhouette itself, stronger where the turning picture is.
float4 Outline(float2 place, float2 radialPlace, float2 pixel)
{
    const float covered = Arranged(silhouette.Sample(silhouetteSampler, place), 0).x;
    const float4 glow = Arranged(outline.Sample(outlineSampler, place), 2);
    const float turning = Arranged(radial.Sample(radialSampler, radialPlace), 3).x;
    return IsClearAt(pixel) ? 0.0 : float4(glow.xyz, glow.w * turning * (1.0 - covered));
}

float4 SelectOverlayOutline(PixelInput input) : SV_Target0
{
    return Tested(Outline(input.texcoord0.xy, input.texcoord1.xy, input.position.xy));
}

float4 SelectOverlayOutlineUnderwater(PixelInput input) : SV_Target0
{
    const float2 ripple = Ripple(input.texcoord2.xy);
    return Tested(Outline(input.texcoord0.xy + ripple * rippleReach.zw, input.texcoord1.xy,
                          Rippled(input.position.xy, ripple)));
}

float4 SelectOverlayOutlineSolid(PixelInput input) : SV_Target0
{
    const float4 glow = Arranged(outline.Sample(outlineSampler, input.texcoord0.xy), 2);
    return Tested(IsClearAt(input.position.xy) ? 0.0 : glow);
}

// ---- The shown vehicle's outline has its textures in other places.

Texture2D<float4> fixRadial : register(t1);
Texture2D<float4> fixSceneDepth : register(t2);
SamplerState fixRadialSampler : register(s1);
SamplerState fixSceneDepthSampler_point : register(s2);

float4 SelectQuickFixApply(PixelInput input) : SV_Target0
{
    static const float kStrength = 1.6;
    const float2 depthPlace = input.position.xy / SizeOf(fixSceneDepth);
    const float stencil = Arranged(fixSceneDepth.Sample(fixSceneDepthSampler_point, depthPlace), 2).z;
    const float turning = Arranged(fixRadial.Sample(fixRadialSampler, input.texcoord1.xy), 1).x;
    const float4 lines = Arranged(source.Sample(sourceSampler, input.texcoord0.xy), 0);
    return Tested(IsKeptClear(stencil) ? 0.0 : float4(lines.xyz, lines.w * turning * kStrength));
}
