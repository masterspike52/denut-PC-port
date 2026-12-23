#include "pixel.hlsli"

// Particles that need more than their texture and colour.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);

float4 ImageAt(float2 place)
{
    return Arranged(image.Sample(imageSampler, place), 0);
}

// ---- With a second texture that lies over the whole emitter.

Texture2D<float4> emitterImage : register(t1);
SamplerState emitterImageSampler : register(s1);

float4 Sprite3dSpatialTexture(PixelInput input) : SV_Target0
{
    const float4 overEmitter = Arranged(emitterImage.Sample(emitterImageSampler, input.texcoord0.zw), 1);
    return Tested(ImageAt(input.texcoord0.xy) * overEmitter * input.colour0);
}

// ---- With a normal map, lit in the eye's space.

Texture2D<float4> normals : register(t1);
SamplerState normalSampler : register(s1);

static float3 lightDirection = c[1].xyz;
static float4 lightColour = c[2];
static float4 ambientColour = c[3];
static float3 halfway = c[4].xyz;
static float4 gleamColour = c[5]; // and how sharp the gleam is

float4 SpriteNormalMapped(PixelInput input) : SV_Target0
{
    const float4 colour = ImageAt(input.texcoord0.xy);
    const float3 bump = Arranged(normals.Sample(normalSampler, input.texcoord0.xy), 1).xyz * 2.0 - 1.0;
    const float3x3 turn = float3x3(input.normal0.xyz, input.normal1.xyz, input.normal2.xyz);
    const float3 normal = mul(turn, Normalized(bump));

    const float3 light = abs(dot(normal, lightDirection)) * lightColour.xyz + ambientColour.xyz;
    const float facing = max(dot(halfway, normal), 0.0);
    const float gleam = gleamColour.w == 0.0 ? 1.0 : pow(facing, gleamColour.w);
    return Tested(float4(colour.xyz * light * input.colour0.xyz + gleam * gleamColour.xyz,
                         colour.w * input.colour0.w));
}

// ---- Pollen, which gets lost in what is close behind it or in front.

Texture2D<float4> sceneDepth : register(t1);
SamplerState sceneDepthSampler_point : register(s1);

static float4 pollenColour = c[0];
static float4 projection = c[1];         // what turns the depth buffer's values into depths in the eye's space
static float2 tileOffset = c[2].xy;      // from the tile's pixels to the viewport's
static const float kPollenSoftness = 2.0; // 1 / the distance at which it's all there

float4 PollenPoint(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    float2 size;
    sceneDepth.GetDimensions(size.x, size.y);
    const float2 pixel = (input.position.xy + tileOffset) / size;
    const float fromFar = 1.0 - Arranged(sceneDepth.Sample(sceneDepthSampler_point, pixel), 1).x;
    const float behind = (fromFar * projection.w + projection.y) / (fromFar * projection.z + projection.x);

    float4 colour = ImageAt(place);
    colour.w *= input.texcoord0.w * saturate(abs(input.texcoord0.x - behind) * kPollenSoftness);
    return Tested(colour * pollenColour);
}
