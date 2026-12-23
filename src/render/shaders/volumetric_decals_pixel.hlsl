#include "effects_pixel.hlsli"

// Ripples and scorch marks on whatever the depth buffer shows inside of a cube.

static const float3 kToLight = float3(2.0, 1.0, 2.0) / 3.0;
static const float kRippleBit = 64.0; // of the stencil, on what the decal may be drawn
static const float kBackgroundBit = 2.0;

static float4 projectionTerms = c[192] * float4(1.0, -1.0, -1.0, 1.0);
static float2 viewScales = c[193].xy;
static const uint kWorldRow = 194; // from the view
static const uint kCubeRow = 197;  // from the world
static float3 eye = float3(c[194].w, c[195].w, c[196].w);
static float ripplePhase = c[200].y;
static float strength = c[200].z;
static float lifeLeft = c[200].w; // as a share

Texture2D<float4> depth : register(t0);
SamplerState depthSampler_point : register(s0);
Texture2D<float4> scorch : register(t1);
SamplerState scorchSampler_linear : register(s1);
Texture2D<float4> stencil : register(t3);
SamplerState stencilSampler_point : register(s3);

struct Surface
{
    float mark;
    float3 inWorld;
    float3 inCube; // from -1 to 1
};

Surface SurfaceAt(PixelInput input)
{
    const float2 place = input.texcoord0.xy / input.texcoord0.z;
    const float seen = TexelAt(depth, depthSampler_point, 0, place).x;
    const float3 inView = PlaceInView(OnScreen(place), seen, projectionTerms, viewScales);

    Surface surface;
    surface.mark = TexelAt(stencil, stencilSampler_point, 3, place).z;
    surface.inWorld = mul(Rows3(kWorldRow), float4(inView, 1.0));
    surface.inCube = mul(Rows3(kCubeRow), float4(surface.inWorld, 1.0));
    return surface;
}

bool IsInside(float3 inCube)
{
    return all(abs(inCube) <= 1.0);
}

// The light on a wave that runs outwards, as the alpha of white.
float RippleLight(Surface surface)
{
    const float2 around = surface.inCube.xz;
    const float distance = length(around);
    const float2 slope = Wave(2.0 * (distance * distance - ripplePhase)) * Normalized(around);
    const float3 onWave = normalize(float3(slope.x, 1.0, slope.y));
    const float3 normal = normalize(lerp(float3(0.0, 1.0, 0.0), onWave, saturate(10.0 * distance)));

    const float3 between = normalize(normalize(eye - surface.inWorld) + kToLight);
    const float gleam = pow(saturate(dot(mul((float3x3)Rows3(kCubeRow), between), normal)), 7.0);
    const float edgeFade = saturate(10.0 - 10.0 * abs(surface.inCube.y)) * saturate(1.0 - distance);
    const float fade = strength * saturate(2.0 * lifeLeft) * edgeFade;
    return saturate((saturate(dot(normal, kToLight)) + gleam) * 0.7 * fade);
}

float4 VolumetricDecalRipple(PixelInput input) : SV_Target0
{
    const Surface surface = SurfaceAt(input);
    if (!HasBit(surface.mark, kRippleBit) || !IsInside(surface.inCube))
        return Tested(0.0);
    return Tested(float4(1.0, 1.0, 1.0, RippleLight(surface)));
}

float4 VolumetricDecalBackground(PixelInput input) : SV_Target0
{
    const Surface surface = SurfaceAt(input);
    const bool isBackground = HasBit(surface.mark, kBackgroundBit);
    if (isBackground && !IsInside(surface.inCube))
        discard;

    const float2 place = surface.inCube.xz * 0.5 + 0.5;
    const float dark = Arranged(scorch.Sample(scorchSampler_linear, place), 1).y;
    const float fade = saturate(4.0 - 4.0 * abs(surface.inCube.y)) * strength * saturate(5.0 * lifeLeft);
    return Tested(float4(0.0, 0.0, 0.0, isBackground ? dark * fade : 0.0));
}
