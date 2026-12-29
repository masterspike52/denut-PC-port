#include "scene_depth.hlsli"
#include "shine.hlsli"

// The scene mirrored in its own shiny surfaces, as far as it's on the screen: a graphics option of the port's own.
// render::SceneEffects::Reflect goes through these from the top down, and reads model_shine.hlsl's pixels with them.
Texture2D<float4> sceneShine : register(t2);
Texture2DMS<float4> sampledSceneShine : register(t2);
Texture2D<float4> shines : register(t3); // the same in the size of the passes
Texture2D<float4> scene : register(t4);
Texture2D<float4> mirrored : register(t5); // the colour times how much of it there is, and that
Texture2D<float2> blocks : register(t6); // Blocks's
Texture2D<float4> sceneTints : register(t7);
Texture2DMS<float4> sampledSceneTints : register(t7);
SamplerState smoothSampler : register(s0);

static const float kFarthest = 400.0; // that a ray goes, in metres
static const float kNearest = 0.25;   // to the eye
static const float kRoughest = 0.15;  // how far a dull surface bends its rays
static const float kHeadOn = 0.5;   // of the strength, where a surface is looked at straight on
static const float kEdge = 0.12;      // of the picture, where what's mirrored fades out
static const int kRefinements = 6;
static const int kBlockSize = 4; // scene_effects.cpp has the same

Shine ShineAt(int2 texel)
{
    return UnpackShine(shines.Load(int3(Inside(texel), 0)).xyz);
}

float4 Shines(float4 position : SV_Position) : SV_Target0
{
    return sceneShine.Load(int3(int2(position.xy) * pixelsPerTexel, 0));
}

float4 ShinesOfSamples(float4 position : SV_Position) : SV_Target0
{
    return sampledSceneShine.Load(int2(position.xy) * pixelsPerTexel, 0);
}

// PositionAt's other way around, between the texels too.
float2 PlaceOf(float3 position)
{
    const float2 onScreen = position.xy / (projection.zw * position.z);
    return (float2(onScreen.x, -onScreen.y) * 0.5 + 0.5) * area.zw + area.xy;
}

// The nearest and the farthest of each block's distances. What isn't in the picture reads as 0, which only makes rays
// look there more closely.
float2 Blocks(float4 position : SV_Position) : SV_Target0
{
    const int2 first = int2(position.xy) * kBlockSize;
    float2 range = distances.Load(int3(first, 0));
    [unroll]
    for (uint i = 1; i < uint(kBlockSize * kBlockSize); ++i)
    {
        const float there = distances.Load(int3(first + int2(i % uint(kBlockSize), i / uint(kBlockSize)), 0));
        range = float2(min(range.x, there), max(range.y, there));
    }
    return range * float2(1.0 - 1.0 / 1024.0, 1.0 + 1.0 / 1024.0); // so that rounding never makes the range smaller
}

// Follows the ray of each shiny texel over the picture, in steps that get longer, until it's behind something.
float4 Trace(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy);
    const Shine shine = ShineAt(texel);
    [branch]
    if (shine.strength <= 0.0)
        return 0.0;
    const float3 from = PositionAt(texel);
    if (from.z >= kFadeEnd)
        return 0.0;

    const float3 look = normalize(from);
    const float turn = Scattered(position.xy + 31.7) * 6.2831853;
    const float bend = (1.0 - shine.polish) * kRoughest * sqrt(Scattered(position.yx + 7.3));
    float3 normal = shine.normal;
    const float3 side = normalize(cross(normal, abs(normal.y) < 0.9 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0)));
    normal = normalize(normal + (side * cos(turn) + cross(normal, side) * sin(turn)) * bend);
    normal = normalize(normal - look * max(dot(normal, look) + 0.02, 0.0)); // one that looks away can't mirror
    const float3 ray = reflect(look, normal);

    const float longest = ray.z < 0.0 ? min(kFarthest, (from.z - kNearest) / -ray.z) : kFarthest;
    const float3 start = from + shine.normal * (0.01 + 0.002 * from.z);
    const float3 end = start + ray * max(longest * 0.98, 0.01);
    const float2 begins = PlaceOf(start);
    const float2 goes = PlaceOf(end) - begins;
    const float2 toBorder = ((goes >= 0.0 ? area.xy + area.zw : area.xy) - begins) / (abs(goes) < 1e-4 ? 1e-4 : goes);
    const bool isInside = min(toBorder.x, toBorder.y) >= 1.0;
    const float last = saturate(min(toBorder.x, toBorder.y));
    const float pixels = length(goes) * last;
    if (pixels < 1.0)
        return 0.0;

    // One over the distance changes evenly along a line on the screen.
    const float2 nearness = 1.0 / float2(start.z, end.z);
    const float perStep = 1.0 / float(sampleCount);
    const float offset = Scattered(position.xy);
    float at = 0.0;
    float away = start.z;
    bool isHit = false;
    [loop]
    for (int i = 0; i < sampleCount && !isHit; i += 4) // four at once, as the card waits for what each round reads
    {
        const float4 steps = float(i) + float4(0.0, 1.0, 2.0, 3.0);
        const float4 shares = (steps + offset + 0.1) * perStep;
        const float4 places = min(max(shares * shares, (steps + 1.0) / pixels), 1.0) * last;
        const float4 aways = 1.0 / lerp(nearness.x, nearness.y, places);
        const float4 placesBefore = float4(at, places.xyz);
        const float4 awaysBefore = float4(away, aways.xyz);
        at = places.w;
        away = aways.w;

        // Most steps are in front of all that's in their block or far behind it, and the blocks fit into the card's cache.
        const float4 most = 0.3 + 0.02 * aways + 1.5 * abs(aways - awaysBefore);
        int2 there[4];
        bool4 isStopped;
        [unroll]
        for (int j = 0; j < 4; ++j)
        {
            there[j] = Inside(int2(begins + goes * places[j]));
            const float2 behind = aways[j] - blocks.Load(int3(uint2(there[j]) / uint(kBlockSize), 0));
            isStopped[j] = behind.x > 0.0 && behind.y < most[j];
        }
        [branch]
        if (!any(isStopped))
            continue;
        [unroll]
        for (int k = 0; k < 4; ++k)
        {
            const float behind = aways[k] - distances.Load(int3(there[k], 0));
            isStopped[k] = behind > 0.0 && behind < most[k];
        }
        [loop]
        for (int n = 0; n < 4 && !isHit && any(isStopped); ++n)
        {
            [branch]
            if (!isStopped[n])
                continue;
            float least = placesBefore[n];
            float end = places[n];
            [unroll]
            for (int j = 0; j < kRefinements; ++j)
            {
                const float middle = 0.5 * (least + end);
                if (1.0 / lerp(nearness.x, nearness.y, middle) > DistanceAt(int2(begins + goes * middle)))
                    end = middle;
                else
                    least = middle;
            }
            const float reached = 1.0 / lerp(nearness.x, nearness.y, end);
            isHit = reached - DistanceAt(int2(begins + goes * end)) < 0.2 + 0.03 * reached;
            at = isHit ? end : at;
        }
    }

    // A ray that nothing stops shows what's behind its end, mostly the sky, unless the end is in front of the eye.
    const float2 place = begins + goes * at;
    if (!isHit && (!isInside || DistanceAt(int2(place)) < away))
        return 0.0;
    const float2 onPicture = (place - area.xy) / area.zw;
    const float2 inside = saturate(min(onPicture, 1.0 - onPicture) / kEdge);
    float share = inside.x * inside.y;
    share *= saturate(1.0 + 1.5 * ray.z); // it would show the backs of things
    share *= saturate((kFadeEnd - from.z) / (kFadeEnd - kFadeStart));
    float2 size;
    scene.GetDimensions(size.x, size.y);
    const float3 colour = scene.SampleLevel(smoothSampler, place * float(pixelsPerTexel) / size, 0.0).xyz;
    return float4(max(colour, 0.0) * share, share);
}

float Closeness(Shine here, float away, int2 other)
{
    const float4 shine = shines.Load(int3(Inside(other), 0));
    const Shine there = UnpackShine(shine.xyz);
    const float alike = saturate(dot(here.normal, there.normal) * 8.0 - 7.0);
    return there.strength > 0.0 ? alike * saturate(1.0 - abs(DistanceAt(other) - away) / Tolerance(away)) : 0.0;
}

// Eleven texels in one direction, without those of other surfaces. Dull surfaces have wider blurs.
float4 Blur(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy);
    const Shine shine = ShineAt(texel);
    [branch]
    if (shine.strength <= 0.0)
        return 0.0;
    const float away = DistanceAt(texel);
    const float width = lerp(4.0, 0.8, shine.polish);
    float4 sum = mirrored.Load(int3(texel, 0));
    float weights = 1.0;
    [loop]
    for (int i = -5; i <= 5; ++i)
    {
        if (i == 0)
            continue;
        const int2 other = texel + direction * i;
        const float weight = exp(-float(i * i) / (2.0 * width * width)) * Closeness(shine, away, other);
        sum += mirrored.Load(int3(Inside(other), 0)) * weight;
        weights += weight;
    }
    return sum / weights;
}

// For a pixel of the scene, what the four texels around it have, by how near and how alike their surfaces are.
float4 MirroredFor(int2 pixel, Shine shine, float away)
{
    const int2 first = int2(uint2(pixel) / uint(pixelsPerTexel));
    const float2 between = float2(pixel - first * pixelsPerTexel) / float(pixelsPerTexel);
    float4 sum = 0.0;
    float weights = 0.0;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const int2 corner = int2(i & 1, i >> 1);
        const float2 shares = corner != 0 ? between : 1.0 - between;
        const float weight = (shares.x * shares.y + 1e-3) * Closeness(shine, away, first + corner);
        sum += mirrored.Load(int3(Inside(first + corner), 0)) * weight;
        weights += weight;
    }
    return weights > 1e-4 ? sum / weights : 0.0;
}

// How much of its colour a surface gives up for what it mirrors: more the flatter it's looked at.
float AmountOf(Shine shine, float2 position)
{
    const float2 place = (position - area.xy * float(pixelsPerTexel)) / (area.zw * float(pixelsPerTexel));
    const float3 look = normalize(float3(float2(place.x * 2.0 - 1.0, 1.0 - place.y * 2.0) * projection.zw, 1.0));
    const float flat = 1.0 - saturate(-dot(look, shine.normal));
    return shine.strength * lerp(kHeadOn, 1.0, flat * flat * flat);
}

// Rays take the place of the game's pictures of the surroundings, which some metals only have their colour from.
float4 Tinted(float4 colour, float3 tint)
{
    return float4(sampleCount ? colour.xyz : colour.xyz * tint, colour.w);
}

float4 Mix(float4 position : SV_Position) : SV_Target0
{
    const int2 pixel = int2(position.xy);
    const Shine shine = UnpackShine(sceneShine.Load(int3(pixel, 0)).xyz);
    if (shine.strength <= 0.0)
        discard;
    const float away = DistanceOf(sceneDepth.Load(int3(pixel, 0)));
    return Tinted(MirroredFor(pixel, shine, away), sceneTints.Load(int3(pixel, 0)).xyz) * AmountOf(shine, position.xy);
}

// The part of a pixel that's shiny counts, and the first sample of that part for what it mirrors.
float4 MixSamples(float4 position : SV_Position) : SV_Target0
{
    const int2 pixel = int2(position.xy);
    float2 size;
    uint count;
    sampledSceneShine.GetDimensions(size.x, size.y, count);
    Shine shine = (Shine)0;
    float3 tint = 1.0;
    float away = 0.0;
    float amount = 0.0;
    [loop]
    for (uint i = 0; i < count; ++i)
    {
        const Shine there = UnpackShine(sampledSceneShine.Load(pixel, i).xyz);
        [branch]
        if (there.strength > 0.0)
        {
            amount += AmountOf(there, position.xy);
            if (shine.strength <= 0.0)
            {
                shine = there;
                tint = sampledSceneTints.Load(pixel, i).xyz;
                away = DistanceOf(sampledSceneDepth.Load(pixel, i));
            }
        }
    }
    if (amount <= 0.0)
        discard;
    return Tinted(MirroredFor(pixel, shine, away), tint) * (amount / float(count));
}
