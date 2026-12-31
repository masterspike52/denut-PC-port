#ifndef DENUT_PARTICLES_SPRITE_HLSLI
#define DENUT_PARTICLES_SPRITE_HLSLI

#include "particles_motion.hlsli"

// Particles that are drawn as points, with the constants that GpuParticleBuffer_Draw in gpu_particles.cpp sets.

Texture2D<float4> shadowDepths : register(t16);
SamplerState shadowSampler_t16 : register(s0);

static const uint kShadowRow = 188;
static const uint kScreenRow = 192;

static float4 widthRow = c[196]; // the projection's, for the points' size
static float halfScreenWidth = c[197].x;
static float time = c[197].z;
static float framesPerSecond = c[197].w;
static float3 colourScale = c[198].xyz;
static float4 depthRow = c[199]; // the view's
static float3 screenRight = c[200].xyz;
static float3 screenUp = c[201].xyz;
static float brightness = c[208].x;
static float2 drag = c[208].yz;
static float sharedEndAlpha = c[208].w;
static float fadeInScale = c[209].x;
static float fadeOutScale = c[209].y;
static float middleScale = c[209].z; // from the end of the fading in to the start of the fading out
static float middleOffset = c[209].w;
static float flickersPerSecond = c[210].x;
static float halfGravity = c[210].y;
static float gravity = c[210].z;

struct SpriteOutput
{
    VertexOutput vertex;
    float pointSize : POINTSIZE;
    float cullDistance : CULL_DISTANCE;
};

// Of a particle that is dead.
SpriteOutput Dropped()
{
    SpriteOutput output = (SpriteOutput)0;
    output.cullDistance = kCulled;
    return output;
}

SpriteOutput PlaceSprite(float3 world, float size)
{
    SpriteOutput output = (SpriteOutput)0;
    const float4 position = mul(Rows4(kScreenRow), float4(world, 1.0));
    Place(output.vertex, position);
    output.pointSize = abs((size * widthRow.x + widthRow.w) / position.w) * halfScreenWidth;
    output.cullDistance = 1.0;
    return output;
}

float ViewDepth(float3 world)
{
    return dot(depthRow, float4(world, 1.0));
}

// Fades in to the first alpha, goes over to the second and fades out. Used is the part of the life that's over.
float FadedAlpha(float used, float startAlpha, float endAlpha)
{
    const float left = 1.0 - used;
    const float first = saturate(left * middleScale - middleOffset);
    const float alpha = startAlpha * saturate(used * fadeInScale) * first +
                        endAlpha * saturate(left * fadeOutScale) * (1.0 - first);
    return alpha;
}

float Flicker(float age)
{
    return Switch(1) ? 0.5 - 0.5 * cos(frac(flickersPerSecond * age) * kTwoPi) : 1.0;
}

// 1 where the sun reaches, 0 in a shadow.
float Sunlit(float3 world)
{
    const float4 position = mul(Rows4(kShadowRow), float4(world, 1.0));
    const float2 where = float2(position.w + position.x, position.w - position.y) * 0.5;
    const float nearest = Arranged(shadowDepths.SampleLevel(shadowSampler_t16, where, 0.0), 16).x;
    return nearest > position.z ? 1.0 : 0.0;
}

#endif
