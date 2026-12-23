#include "pixel.hlsli"

// A shadow ball darkens what is inside it, more so where the sun doesn't reach. A cube round the ball is drawn.

Texture2D<float4> sceneDepth : register(t0);
Texture2D<float4> shadowMap : register(t1);
SamplerState sceneDepthSampler : register(s0);
SamplerState shadowMapSampler : register(s1);

static float2 tileOffset = c[0].wx; // from the tile's pixels to the viewport's
static float2 projection = c[1].xy; // what turns the depth buffer's values into depths in the eye's space
static float4 ball = c[2];          // its middle in the eye's space, and 1 / the width of its soft edge
static float edgeStart = c[3].x;    // where that edge starts, in its widths
static const uint kLightRow = 4;    // the constants with the matrix from the eye's space to the shadow map
static float4 sharesInShadow = c[8];
static float4 sharesInLight = c[9];

// Where the thing is that this pixel shows, in the eye's space, on the line through the cube's own place.
float3 ScenePosition(float2 pixel, float3 onCube)
{
    float2 size;
    sceneDepth.GetDimensions(size.x, size.y);
    const float2 place = (floor(pixel) + tileOffset) / size;
    const float value = Arranged(sceneDepth.SampleLevel(sceneDepthSampler, place, 0.0), 0).x;
    const float depth = projection.y / (projection.x - value);
    return onCube * (depth / onCube.z);
}

bool IsInShadow(float3 position)
{
    const float3x4 toLight = float3x4(c[kLightRow], c[kLightRow + 1], c[kLightRow + 2]);
    const float3 light = mul(toLight, float4(position, 1.0));
    const float2 place = light.xy * float2(0.5, -0.5) + 0.5;
    return light.z > Arranged(shadowMap.SampleLevel(shadowMapSampler, place, 0.0), 1).x;
}

float4 ShadowBall(PixelInput input) : SV_Target0
{
    const float3 position = ScenePosition(input.position.xy, input.texcoord0.xyz);
    const float4 shares = IsInShadow(position) ? sharesInShadow : sharesInLight;
    const float outwards = sqrt(saturate(distance(position, ball.xyz) * ball.w - edgeStart));
    return Tested(saturate(float4((outwards * shares.x + shares.y).xxx, outwards * shares.w + shares.z)));
}
