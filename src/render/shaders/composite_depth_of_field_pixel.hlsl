#include "composite.hlsli"

// The frame with a blurred copy of it blended in where it's out of focus.

struct FrameOutput
{
    float4 colour : SV_Target0;
    float depth : SV_Depth;
};

Texture2D<float4> scene : register(t0);
Texture2D<float4> sceneDepth : register(t1);
Texture2D<float4> blurred : register(t2);
Texture2D<float4> sceneStencil : register(t3); // the depth buffer again, as a colour
SamplerState sceneSampler_point : register(s0);
SamplerState sceneDepthSampler_point : register(s1);
SamplerState blurredSampler_linear : register(s2);
SamplerState sceneStencilSampler_point : register(s3);

static float4 focus = c[192]; // how fast it blurs nearer and farther, and between which distances it's sharp
static float4 projection = c[193];
static float mostBlur = c[194].w;

static float4 fogRamps = c[195]; // a scale and an offset by depth for the fog, then for how grey it gets
static float2 fogAmounts = c[196].xy;
static float3 fogColour = c[197].xyz;

float4 AtTexel(Texture2D<float4> image, SamplerState imageSampler, uint slot, float2 place)
{
    return Arranged(image.Sample(imageSampler, place + 0.5 / SizeOf(image)), slot);
}

float BlurAt(float distance)
{
    const float pastNear = distance - focus.z;
    const float beforeFar = focus.w - distance;
    if (pastNear >= 0.0 && beforeFar >= 0.0)
        return 0.0;
    const float rate = pastNear <= 0.0 ? focus.x : focus.y;
    return min(saturate(min(abs(pastNear), abs(beforeFar)) * rate), mostBlur);
}

FrameOutput Focused(PixelInput input)
{
    const float2 place = input.texcoord0.xy;
    const float3 soft = AtTexel(blurred, blurredSampler_linear, 2, input.texcoord1.xy).xyz;
    FrameOutput output;
    output.colour = AtTexel(scene, sceneSampler_point, 0, place);
    output.depth = AtTexel(sceneDepth, sceneDepthSampler_point, 1, place).x;
    output.colour.xyz = lerp(output.colour.xyz, soft, BlurAt(-ViewZ(1.0 - output.depth, projection)));
    return output;
}

FrameOutput BanjoDepthOfField(PixelInput input)
{
    FrameOutput output = Focused(input);
    output.colour = Tested(output.colour);
    return output;
}

// The farther the greyer and the more fog, but for what has the stencil's lowest bit.
FrameOutput BanjoDepthOfFieldAndFog(PixelInput input)
{
    FrameOutput output = Focused(input);
    const float2 stencilPlace = input.position.xy / SizeOf(sceneStencil);
    const float stencil = Arranged(sceneStencil.Sample(sceneStencilSampler_point, stencilPlace), 3).z;
    if (frac(stencil * 128.0) <= 0.5)
    {
        const float2 left = 1.0 - saturate(output.depth * fogRamps.xz + fogRamps.yw) * fogAmounts;
        const float3 greyed = lerp(dot(output.colour.xyz, kLuminance), output.colour.xyz, left.y);
        output.colour.xyz = lerp(fogColour, greyed, left.x);
    }
    output.colour = Tested(output.colour);
    return output;
}

// ---- The vehicle editor's: a wide blur, and a blend of it by the distance from what's in focus.

Texture2D<float4> editorBlurred : register(t1);
Texture2D<float4> editorDepth : register(t2);
SamplerState sceneSampler_linear : register(s0);
SamplerState editorBlurredSampler_linear : register(s1);
SamplerState editorDepthSampler_point : register(s2);

static float editorFocus = c[193].x; // where it's sharp
static float editorSpread = c[193].y;

// The ninth texel, at (6, 6), isn't in the game's sum either, so the blur is a little darker.
float4 WideBlur(PixelInput input) : SV_Target0
{
    static const int2 kTexels[8] = {{0, 0}, {6, 0}, {-6, 0}, {0, 6}, {0, -6}, {-6, 6}, {6, -6}, {-6, -6}};
    float3 sum = 0.0;
    [unroll]
    for (uint i = 0; i < 8; ++i)
        sum += Arranged(scene.Sample(sceneSampler_linear, input.texcoord0.xy, kTexels[i]), 0).xyz;
    return Tested(float4(sum / 9.0, 1.0));
}

float4 BlendWideBlur(PixelInput input) : SV_Target0
{
    static const float kMostBlur = 0.85;
    const float2 place = input.texcoord0.xy;
    const float3 sharp = Arranged(scene.Sample(sceneSampler_point, place), 0).xyz;
    const float3 soft = Arranged(editorBlurred.Sample(editorBlurredSampler_linear, place), 1).xyz;
    const float depth = Arranged(editorDepth.Sample(editorDepthSampler_point, place), 2).x;
    const float away = abs(editorFocus - 1.0 / depth) * editorSpread;
    return Tested(float4(lerp(sharp, soft, min(saturate(1.0 - 1.0 / away), kMostBlur)), 1.0));
}
