#include "pixel.hlsli"
#include "water_common.hlsli"

// The swamp's surface: two layers of one texture that move over each other and seem to have a height.

static const float kParallax = -0.05;

static float sunShare = c[242].w; // how much of the light the sun is
static float3 highlightColour = c[243].xyz;
static float highlightOpacity = c[244].w;
static float highlightSharpness = c[245].x;
static float3 light = c[247].xyz;
static float scale = c[248].w;
static float3 eye = c[254].xyz;

Texture2D<float4> colours : register(t6);
Texture2D<float4> normals : register(t7);
Texture2D<float4> heights : register(t8);
SamplerState colourSampler_linear_miplinear : register(s6);
SamplerState normalSampler_linear_miplinear : register(s7);
SamplerState heightSampler_linear_miplinear : register(s8);

float4 Swamp(PixelInput input) : SV_Target0
{
    const float3 look = Normalized(input.texcoord0.xyz - eye);
    float4 places = input.texcoord1 * scale * 2.0;
    const float height = Arranged(heights.Sample(heightSampler_linear_miplinear, places.xy), 8).x +
                         Arranged(heights.Sample(heightSampler_linear_miplinear, places.zw), 8).x;
    places += look.xzxz * height * kParallax;

    // The second layer's normal has the same value for both sides.
    float3 normal = UnpackNormal(Arranged(normals.Sample(normalSampler_linear_miplinear, places.xy), 7).xy);
    normal.xz += Arranged(normals.Sample(normalSampler_linear_miplinear, places.zw), 7).y * 2.0 - 1.0;
    normal = Normalized(normal);

    const float3 colour = Arranged(colours.Sample(colourSampler_linear_miplinear, places.xy), 6).xyz +
                          Arranged(colours.Sample(colourSampler_linear_miplinear, places.zw), 6).xyz * 0.5;
    const float sunlight = lerp(1.0, saturate(dot(normal, -light)), sunShare);
    const float highlight = Power(saturate(dot(reflect(look, normal), -light)), highlightSharpness);
    const float3 highlights = highlight * highlightColour;
    return Tested(float4(colour * sunlight + highlights, highlightOpacity * highlights.x));
}
