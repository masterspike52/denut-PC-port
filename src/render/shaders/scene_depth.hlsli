#ifndef DENUT_SCENE_DEPTH_HLSLI
#define DENUT_SCENE_DEPTH_HLSLI

// Where the scene's surfaces are, from its depths, for what the graphics options add to it. All of it reads single
// texels. render::ScenePassConstants is b0.
cbuffer ScenePassConstants : register(b0)
{
    float4 area;         // the viewport in the pass's texels: its left, its top, its width and its height
    float4 projection;   // the depth's scale, with 1 added, and offset, and one over the scales of x and y
    int2 direction;      // of the blur
    int pixelsPerTexel;  // the scene's
    int sampleCount;     // 0 when rays have found what's mirrored
};

Texture2D<float> sceneDepth : register(t0);
Texture2DMS<float> sampledSceneDepth : register(t0);
Texture2D<float> distances : register(t1);

static const float kFadeStart = 150.0; // in metres, as all that's in the eye's space
static const float kFadeEnd = 250.0;

// The scene's depths go from 1 at the near plane to 0 at the far one.
float DistanceOf(float depth)
{
    return projection.y / (projection.x - depth);
}

int2 Inside(int2 texel)
{
    const int2 first = int2(area.xy);
    return clamp(texel, first, first + int2(area.zw) - 1);
}

float DistanceAt(int2 texel)
{
    return distances.Load(int3(Inside(texel), 0));
}

// In the eye's space, with z going away from it. A texel has what's in the first of its pixels.
float3 PositionOf(int2 texel, float away)
{
    const float2 place = (float2(texel) + 0.5 / float(pixelsPerTexel) - area.xy) / area.zw;
    const float2 onScreen = float2(place.x * 2.0 - 1.0, 1.0 - place.y * 2.0);
    return float3(onScreen * projection.zw * away, away);
}

float3 PositionAt(int2 texel)
{
    texel = Inside(texel);
    return PositionOf(texel, distances.Load(int3(texel, 0)));
}

float Tolerance(float away)
{
    return 0.05 * away + 0.05;
}

// Another number from 0 to 1 for each pixel, spread evenly over those next to each other.
float Scattered(float2 position)
{
    return frac(52.9829189 * frac(dot(position, float2(0.06711056, 0.00583715))));
}

#endif
