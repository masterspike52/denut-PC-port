#include "ray_scene.hlsli"
#include "rays.hlsli"
#include "shine.hlsli"

// The light on the scene for the RTX options. render::RayPasses goes through these from the top down, and
// model_lighting.hlsli reads what comes of it.
Texture2D<float> depths : register(t0);
Texture2D<float4> soft : register(t1);     // the light from around, and how open the corners are
Texture2D<float4> sharp : register(t2);    // how much there is of the sun and of the lamps, and for how many frames it's known
Texture2D<float4> surfaces : register(t3); // the normal, and the distance or 0
Texture2D<float4> lastSoft : register(t4);
Texture2D<float4> lastSharp : register(t5);
Texture2D<float4> lastSurfaces : register(t6);
Texture2D<float> mirrorDistances : register(t7); // from the eye, of what the next one has
Texture2D<float4> shines : register(t8);         // model_shine.hlsl's
Texture2D<float4> picture : register(t9);        // the scene, as far as it's drawn
Texture2D<float> meter : register(t10);          // Meter's
SamplerState pictureSampler : register(s1);

static const float kFarthestBounce = 80.0; // in metres
static const float kCornerReach = 2.5;
static const float kSunSize = 0.008;  // half of what it covers, for shadows that get softer farther away
static const float kLampSize = 0.08;
static const float kLampHousing = 0.4; // around a lamp, where the thing that it's in doesn't count
static const float kBounceSpread = 0.1;
static const float kMostBounce = 4.0;
static const float kGlowStrength = 4.0; // the game's glowing colours end at 1, which is no more than lit ones have
static const float kAimedFrom = 1.0;  // in metres: nearer than that, what shines is only found by luck, which is easy
static const float kAimedAlone = 2.0; // and farther away than that, only by the rays that are aimed at it
static const float kMostAimed = 16.0;
static const uint kAimedTries = 4; // places on a thing that one ray is picked from
static const float kAimedSpread = 0.3;
static const uint kMostPanes = 4; // see-through things that one ray counts
static const float kLeastPane = 0.5; // in metres: what's nearer is a part of what it lies on, such as a portal's picture
static const float kMostSoftFrames = 32.0;
static const float kMostSharpFrames = 10.0;
static const float kClosed = 0.02; // the light that's left in a corner
static const float kHueShare = 0.5; // of a surface's hue in the light that has bounced around it
static const float kSkyDistance = 100000.0;

// The overhaul's.
static const float kNaturalSunSize = 0.012;
static const float kSkyLight = 0.55;     // times a sky's own colours
static const float kLeastSkyLight = 0.04; // of the sun, that the darkest sky still has
static const float kNightSkyLight = 0.25;
static const float kNaturalGlow = 20.0;
static const float kLeastSlant = 0.2; // so that no single ray makes the light lean by itself

struct Traced
{
    float4 soft : SV_Target0;
    float4 sharp : SV_Target1;
    float4 surface : SV_Target2;
};

struct Lights
{
    float4 soft : SV_Target0;
    float4 sharp : SV_Target1;
};

// A triangle over the whole viewport.
float4 FullVertex(uint number : SV_VertexID) : SV_Position
{
    return float4(number == 1 ? 3.0 : -1.0, number == 2 ? -3.0 : 1.0, 0.0, 1.0);
}

float DistanceAt(int2 texel)
{
    return projection.y / (projection.x - depths.Load(int3(Inside(texel), 0)));
}

float3 WorldAt(int2 texel)
{
    texel = Inside(texel);
    return WorldOf(texel, DistanceAt(texel));
}

// The surface's slope is that of the side where the distance changes less, or it would bend at edges.
float3 NormalAt(int2 texel, float3 here, float away, float3 eye)
{
    const float4 around = float4(DistanceAt(texel + int2(1, 0)), DistanceAt(texel - int2(1, 0)),
                                 DistanceAt(texel + int2(0, 1)), DistanceAt(texel - int2(0, 1)));
    const float4 change = abs(around - away);
    const float3 across = change.x < change.y ? WorldAt(texel + int2(1, 0)) - here : here - WorldAt(texel - int2(1, 0));
    const float3 down = change.z < change.w ? WorldAt(texel + int2(0, 1)) - here : here - WorldAt(texel - int2(0, 1));
    const float3 slope = cross(down, across);
    const float3 toEye = eye - here;
    const float square = dot(slope, slope);
    const float3 normal = square > 0.0 ? slope * rsqrt(square) : normalize(toEye);
    return dot(normal, toEye) < 0.0 ? -normal : normal;
}

// Whether the sun gets there. As in the game's shadow maps, what's nearer to it than their depth begins doesn't count.
float SunReach(float3 from, uint2 texel, uint number)
{
    const float3 middle = normalize(sunDirection.xyz);
    const float size = IsNatural() ? kNaturalSunSize : kSunSize;
    const float3 direction = normalize(middle + InDisc(middle, size, Scattered(texel, number)));
    const float farthest = dot(float4(from, 1.0), sunDepth) / max(-dot(sunDepth.xyz, direction), 1e-6);
    return farthest > 0.0 && IsBlocked(from, direction, farthest, kRayMaskCaster) ? 0.0 : 1.0;
}

// Goes through several things and picks one, each as often as its weight has it: whether this one takes the last one's
// place. all is the sum of the weights so far, and pick a random number that stays one.
bool IsPicked(float weight, inout float all, inout float pick)
{
    all += weight;
    if (weight > 0.0 && pick * all < weight)
    {
        pick = pick * all / weight;
        return true;
    }
    if (all > weight)
        pick = (pick * all - weight) / (all - weight);
    return false;
}

// Whether the light of one lamp gets there, each picked as often as it counts there.
float LampReach(uint2 texel, float3 from, float3 normal)
{
    const float2 random = Scattered(texel, 1);
    float all = 0.0;
    float pick = random.x;
    uint picked = 0;
    [loop]
    for (uint i = 0; i < lampCount; ++i)
    {
        if (IsPicked(Brightness(LampAt(lamps[i], from, normal)), all, pick))
            picked = i;
    }
    if (all <= 0.0)
        return 1.0;
    const float3 offset = lamps[picked].position - from;
    const float distance = length(offset);
    const float3 direction = offset / max(distance, 1e-4);
    const float3 to = offset + InDisc(direction, kLampSize, Scattered(texel, 2));
    const float farthest = distance - kLampHousing;
    return farthest > 0.0 && IsBlocked(from, normalize(to), farthest, kRayMaskSolid) ? 0.0 : 1.0;
}

// The light of something that shines by itself.
float3 ShineOf(float3 glow)
{
    return IsNatural() ? LightOf(glow) * kNaturalGlow : glow * kGlowStrength;
}

// How much of it the aimed rays have at that distance. The others have the rest.
float AimedShare(float distance)
{
    return smoothstep(kAimedFrom, kAimedAlone, distance);
}

// Adds to some light what the thing shines with that it comes from.
float3 WithShine(float3 light, SurfaceHit there, float distance)
{
    const float3 shine = effects & kRaysForGlow ? ShineOf(there.glow) : 0.0;
    return there.isAimed ? min(light, kMostBounce) + shine * (1.0 - AimedShare(distance)) : min(light + shine, kMostBounce);
}

// The light from a place on one of the things that shine, which are each picked as often as they seem to count here.
float3 AimedLight(uint2 texel, float3 from, float3 normal, uint number, out float3 direction)
{
    direction = normal;
    float all = 0.0;
    float pick = Scattered(texel, number).x;
    float chosen = 0.0;
    uint picked = 0;
    [loop]
    for (uint i = 0; i < glowCount; ++i)
    {
        const float3 offset = glows[i].middle - from;
        const float radius = glows[i].radius;
        const float square = dot(offset, offset);
        const float above = saturate((dot(offset, normal) + radius) / (sqrt(square) + radius));
        const float weight = above * glows[i].power / max(square, 0.25 * radius * radius + 0.25);
        if (IsPicked(weight, all, pick))
        {
            picked = i;
            chosen = weight;
        }
    }
    if (chosen <= 0.0)
        return 0.0;

    const Glow glow = glows[picked];
    const RaySurface surface = raySurfaces[glow.surface];
    if (!surface.stride || !surface.isAimed) // the scene left it out
        return 0.0;
    RayHit hit = (RayHit)0;
    hit.surface = glow.surface;
    hit.toWorld = float3x4(glow.toWorld[0], glow.toWorld[1], glow.toWorld[2]);
    float sum = 0.0;
    [loop]
    for (uint j = 0; j < kAimedTries; ++j)
    {
        // These are new ones each frame, or a texel's frames would always take the same places together.
        const float2 which = Scattered(texel, number + 1 + 2 * j + 64 * (frame % 1024 + 1));
        const float2 where = Scattered(texel, number + 2 + 2 * j + 64 * (frame % 1024 + 1));
        const uint primitive = min(uint(which.x * glow.triangles), glow.triangles - 1);
        const uint3 corners = CornersOf(surface, primitive);
        const float3 first = PositionOfCorner(surface, corners.x);
        const float3 across = mul((float3x3)hit.toWorld, PositionOfCorner(surface, corners.y) - first);
        const float3 down = mul((float3x3)hit.toWorld, PositionOfCorner(surface, corners.z) - first);
        const float2 between = float2(1.0 - where.y, where.y) * sqrt(where.x);
        const float3 offset = mul(hit.toWorld, float4(first, 1.0)) + across * between.x + down * between.y - from;
        const float distance = max(length(offset), 0.01);
        const float3 to = offset / distance;
        const float facing = -0.5 * dot(cross(across, down), to); // times the triangle's area
        const float weight = saturate(dot(normal, to)) * (glow.turn == 0.0 ? abs(facing) : max(facing * glow.turn, 0.0)) *
                             AimedShare(distance) / (distance * distance);
        float random = which.y;
        float total = sum;
        if (IsPicked(weight, total, random))
        {
            hit.distance = distance;
            hit.primitive = primitive;
            hit.between = between;
            direction = to;
        }
        sum = total;
    }
    const float reach = hit.distance * 0.998 - 0.01;
    if (sum <= 0.0 || (surface.alphaReference > 0.0 && !IsSolidAt(hit.surface, hit.primitive, hit.between)) ||
        IsBlocked(from, direction, reach, kRayMaskSolid, RAY_FLAG_CULL_BACK_FACING_TRIANGLES))
        return 0.0;
    const SurfaceHit there = LookAt(hit, direction, kAimedSpread);
    const float often = sum / float(kAimedTries) * float(glow.triangles) * all / (chosen * 3.14159265);
    return min(ShineOf(there.glow) * there.shares.x * often, kMostAimed);
}

// What comes from that direction where nothing is in the way.
float3 SkyFrom(float3 direction)
{
    [branch]
    if (!IsNatural())
        return AmbientFrom(direction);
    [branch]
    if (skyLight <= 0.0)
        return 0.0;
    const float3 least = natural.sun * (kLeastSkyLight * skyLight);
    RayHit hit;
    [branch]
    if (!FindHit(EyePosition(), direction, 0.0, kSkyDistance, kRayMaskSky, hit))
        return least + AmbientOn(direction);
    const SurfaceHit there = LookAt(hit, direction, kBounceSpread);
    return LightOf(there.glow + there.colour) * ((isNight ? kNightSkyLight : kSkyLight) * skyLight) + least;
}

// The light from around on a surface somewhere, which the frame before found if it had that place in it. This way each
// frame's light has bounced once more.
float3 LightAround(float3 position, float3 normal)
{
    const float3 unknown = AmbientOn(normal);
    [branch]
    if (!hasLast)
        return unknown;
    const float4 world = float4(position, 1.0);
    const float away = -dot(world, lastView[2]);
    const float2 onScreen = float2(dot(world, lastView[0]), dot(world, lastView[1])) / (lastProjection.zw * max(away, 1e-4));
    const float2 place = float2(onScreen.x, -onScreen.y) * 0.5 + 0.5;
    if (away <= 1e-4 || any(place != saturate(place)))
        return unknown;
    const int3 there = int3(Inside(int2(area.xy + place * area.zw)), 0);
    const float4 last = lastSurfaces.Load(there);
    const bool isSame = last.z > 0.0 && abs(last.z - away) < 0.03 * away + 0.1 && dot(UnpackNormal(last.xy), normal) > 0.5;
    return isSame ? lastSoft.Load(there).xyz : unknown;
}

// LightFrom for the overhaul.
float3 NaturalLightFrom(SurfaceHit there, float3 position, uint2 texel, uint number)
{
    float3 light = LightAround(position, there.normal);
    const float facing = saturate(dot(sunDirection.xyz, there.normal));
    [branch]
    if (facing > 0.0)
        light += facing * SunReach(position, texel, number) * natural.sun;
    [loop]
    for (uint i = 0; i < lampCount; ++i)
        light += LampAt(lamps[i], position, there.normal);
    return light * AlbedoOf(there.colour);
}

// What a surface that a ray hit gives back of the light on it, and what it shines by itself.
float3 LightFrom(RayHit hit, float3 from, float3 direction, uint2 texel, uint number)
{
    const SurfaceHit there = LookAt(hit, direction, kBounceSpread);
    [branch]
    if (IsNatural())
    {
        const float3 position = from + direction * hit.distance + there.normal * (0.01 + 0.001 * hit.distance);
        return WithShine(NaturalLightFrom(there, position, texel, number), there, hit.distance);
    }
    float3 light = 0.0;
    [branch]
    if (effects & kRaysForBounce)
    {
        const float3 position = from + direction * hit.distance + there.normal * (0.01 + 0.001 * hit.distance);
        const float facing = saturate(dot(sunDirection.xyz, there.normal));
        [branch]
        if (facing > 0.0)
            light += facing * SunReach(position, texel, number) * SunColour();
        [loop]
        for (uint i = 0; i < lampCount; ++i)
            light += LampAt(lamps[i], position, there.normal);
        light *= there.colour;

        // What has bounced more often: in all but corners it adds up to the game's light, in the hue of what's around.
        const float3 hue = lerp(1.0, there.colour / max(Brightness(there.colour), 0.05), kHueShare);
        light += lerp(AmbientOn(there.normal) * there.colour, AmbientFrom(direction) * hue,
                      saturate(hit.distance / kCornerReach));
    }
    return WithShine(light, there, hit.distance);
}

// The next see-through thing on the way after the one at that distance.
bool FindPane(float3 from, float3 direction, float after, float farthest, out RayHit pane)
{
    const float nearest = after * 1.0001 + 0.001;
    pane = (RayHit)0;
    return nearest < farthest && FindHit(from, direction, nearest, farthest, kRayMaskSeeThrough, pane);
}

// The same with what shines of the see-through things on the way, as far as that isn't left to the aimed rays.
float3 LightThrough(float3 light, float3 from, float3 direction, float farthest)
{
    farthest = min(farthest, kAimedAlone);
    float3 shine = 0.0;
    float left = 1.0; // how much of what's farther away still gets here
    RayHit pane = (RayHit)0;
    pane.distance = kLeastPane;
    [loop]
    for (uint i = 0; i < kMostPanes && (effects & kRaysForGlow); ++i)
    {
        if (!FindPane(from, direction, pane.distance, farthest, pane))
            break;
        const SurfaceHit there = LookAt(pane, direction, kBounceSpread);
        shine += WithShine(0.0, there, pane.distance) * (left * there.shares.x);
        left *= there.shares.y;
    }
    return light * left + shine;
}

Traced Trace(float4 position : SV_Position)
{
    const int2 texel = int2(position.xy);
    Traced traced;
    traced.soft = float4(0.0, 0.0, 0.0, 1.0);
    traced.sharp = float4(1.0, 1.0, 0.0, 0.0);
    traced.surface = 0.0;
    [branch]
    if (depths.Load(int3(Inside(texel), 0)) <= 0.0)
        return traced;

    const float away = DistanceAt(texel);
    const float3 here = WorldAt(texel);
    const float3 eye = EyePosition();
    const float3 normal = NormalAt(texel, here, away, eye);
    const float3 from = here + (normal + normalize(eye - here)) * (0.01 + texelAngle * away);
    traced.surface = float4(PackNormal(normal), away, 0.0);

    [branch]
    if ((effects & kRaysForSun) && any(sunColour.xyz > 0.0))
        traced.sharp.x = SunReach(from, uint2(texel), 0);
    [branch]
    if ((effects & kRaysForLights) && lampCount)
        traced.sharp.y = LampReach(uint2(texel), from, normal);

    const bool isLit = (effects & (kRaysForBounce | kRaysForGlow)) != 0;
    [branch]
    if (isLit || (effects & kRaysForCorners))
    {
        float4 sum = 0.0;
        float2 lean = 0.0;
        float3 side;
        float3 other;
        SidesOf(normal, side, other);
        [loop]
        for (uint i = 0; i < raysAround; ++i)
        {
            const float3 direction = Around(normal, Scattered(uint2(texel), 3 + 2 * i));
            float farthest = isLit ? kFarthestBounce : kCornerReach;
            float3 light = 0.0;
            float open = 1.0;
            RayHit hit;
            [branch]
            if (FindHit(from, direction, 0.0, farthest, kRayMaskSolid, hit))
            {
                farthest = hit.distance;
                open = saturate(farthest / kCornerReach);
                open = open * open * (1.0 - kClosed) + kClosed;
                [branch]
                if (isLit)
                    light = LightFrom(hit, from, direction, uint2(texel), 4 + 2 * i);
            }
            else if (effects & kRaysForBounce)
            {
                light = min(SkyFrom(direction), kMostBounce);
            }
            light = LightThrough(light, from, direction, farthest);
            sum += float4(light, open);
            lean += float2(dot(direction, side), dot(direction, other)) *
                    (Brightness(light) / max(dot(direction, normal), kLeastSlant));
        }
        sum /= float(raysAround);
        lean /= float(raysAround);
        [branch]
        if (glowCount)
        {
            float3 direction;
            const float3 light = AimedLight(uint2(texel), from, normal, 32, direction);
            sum.xyz += light;
            lean += float2(dot(direction, side), dot(direction, other)) *
                    (Brightness(light) / max(dot(direction, normal), kLeastSlant));
        }
        traced.soft = float4(sum.xyz, effects & kRaysForCorners ? sum.w : 1.0);
        if (IsNatural()) // whose light has the corners' shade in it already
        {
            traced.soft.w = lean.x;
            traced.sharp.w = lean.y;
        }
    }
    return traced;
}

// Adds the frame to those before it, wherever they had the same place in the picture.
Lights Gather(float4 position : SV_Position)
{
    const int2 texel = int2(position.xy);
    const float4 surface = surfaces.Load(int3(texel, 0));
    Lights lights;
    lights.soft = soft.Load(int3(texel, 0));
    lights.sharp = sharp.Load(int3(texel, 0));
    lights.sharp.z = 0.0;
    [branch]
    if (surface.z <= 0.0 || !hasLast)
        return lights;

    const float4 world = float4(WorldOf(texel, surface.z), 1.0);
    const float away = -dot(world, lastView[2]);
    [branch]
    if (away <= 0.0)
        return lights;
    const float2 onScreen = float2(dot(world, lastView[0]), dot(world, lastView[1])) / (lastProjection.zw * away);
    const float2 place = (float2(onScreen.x, -onScreen.y) * 0.5 + 0.5) * area.zw + area.xy - 0.5;
    const int2 first = int2(floor(place));
    const float2 between = place - floor(place);
    const float3 normal = UnpackNormal(surface.xy);
    const float perTolerance = 1.0 / (0.02 * away + 0.05);
    float4 softSum = 0.0;
    float4 sharpSum = 0.0;
    float weights = 0.0;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const int2 corner = int2(i & 1, i >> 1);
        const int2 there = first + corner;
        const float4 last = lastSurfaces.Load(int3(there, 0));
        const float2 shares = corner != 0 ? between : 1.0 - between;
        const bool isSame = all(there == Inside(there)) && last.z > 0.0 && abs(last.z - away) * perTolerance < 1.0 &&
                            dot(UnpackNormal(last.xy), normal) > 0.5;
        const float weight = isSame ? shares.x * shares.y : 0.0;
        softSum += lastSoft.Load(int3(there, 0)) * weight;
        sharpSum += lastSharp.Load(int3(there, 0)) * weight;
        weights += weight;
    }
    [branch]
    if (weights < 0.05)
        return lights;
    softSum /= weights;
    sharpSum /= weights;

    // Shadows can move, so the frames before only count as far as there's something like them around.
    float2 least = lights.sharp.xy;
    float2 most = lights.sharp.xy;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const float2 near = sharp.Load(int3(Inside(texel + int2(x, y)), 0)).xy;
            least = min(least, near);
            most = max(most, near);
        }
    }
    const float frames = min(sharpSum.z + 1.0, kMostSoftFrames);
    lights.soft = lerp(softSum, lights.soft, 1.0 / (frames + 1.0));
    lights.sharp.xy = lerp(clamp(sharpSum.xy, least, most), lights.sharp.xy, 1.0 / (min(frames, kMostSharpFrames) + 1.0));
    lights.sharp.z = frames;
    lights.sharp.w = lerp(sharpSum.w, lights.sharp.w, 1.0 / (frames + 1.0));
    return lights;
}

// Nine texels that lie on the same surface, farther and farther apart with each time.
Lights Smooth(float4 position : SV_Position)
{
    const int2 texel = int2(position.xy);
    const float4 surface = surfaces.Load(int3(texel, 0));
    Lights lights;
    lights.soft = soft.Load(int3(texel, 0));
    lights.sharp = sharp.Load(int3(texel, 0));
    [branch]
    if (surface.z <= 0.0)
        return lights;
    const float3 here = WorldOf(texel, surface.z);
    const float3 normal = UnpackNormal(surface.xy);
    const float perTolerance = 1.0 / (0.01 + 2.0 * texelAngle * surface.z);
    const bool isSharpToo = step <= 2;
    float4 softSum = lights.soft;
    float3 sharpSum = lights.sharp.xyw;
    float weights = 1.0;
    [loop]
    for (int i = 0; i < 9; ++i)
    {
        const int2 side = int2(i % 3, i / 3) - 1;
        const int2 there = texel + side * step;
        if (i == 4 || any(there != Inside(there)))
            continue;
        const float4 other = surfaces.Load(int3(there, 0));
        const float apart = abs(dot(WorldOf(there, other.z) - here, normal)) * perTolerance;
        const float alike = saturate(dot(UnpackNormal(other.xy), normal));
        const float weight = other.z > 0.0 ? exp(-apart) * pow(alike, 16.0) * (side.x && side.y ? 0.5 : 0.7) : 0.0;
        softSum += soft.Load(int3(there, 0)) * weight;
        sharpSum += sharp.Load(int3(there, 0)).xyw * weight;
        weights += weight;
    }
    lights.soft = softSum / weights;
    lights.sharp.w = sharpSum.z / weights;
    if (isSharpToo)
        lights.sharp.xy = sharpSum.xy / weights;
    return lights;
}

// ---- What's mirrored. A ray shows the picture's own colour where that has what it hit, and else one worked out here.

static const float kFarthestMirrored = 2000.0;
static const float kMirrorFadeStart = 150.0; // as in scene_depth.hlsli
static const float kMirrorFadeEnd = 250.0;
static const float kRoughest = 0.15; // how far a dull surface bends its rays
static const float kHeadOnShare = 0.4; // of what reflections.hlsl takes, as rays always find something to mirror
static const float kDullShare = 0.4;
static const float kMixesHeadOn = 0.5; // reflections.hlsl's kHeadOn
static const float kMetalShine = 1.7; // the overhaul's, as the game's pictures are brighter than what's really around a metal
static const float kPictureEdge = 0.04; // where the picture's colours turn into those worked out
static const float3 kNoWaterPicture = float3(0.251, 0.314, 0.502); // the game's own, where there's nothing

// Where that is in the picture, from 0 to 1. w is 1 for a place and 0 for a direction. False behind the eye.
bool PlaceInPicture(float4 at, out float2 place, out float away)
{
    away = -dot(at, view[2]);
    const float2 onScreen = float2(dot(at, view[0]), dot(at, view[1])) / (projection.zw * max(away, 1e-4));
    place = float2(onScreen.x, -onScreen.y) * 0.5 + 0.5;
    return away > 1e-4 && all(place == saturate(place));
}

float3 PictureAt(float2 place)
{
    return max(picture.SampleLevel(pictureSampler, (area.xy + place * area.zw) / float2(size), 0.0).xyz, 0.0);
}

// How much the picture counts for that place in the world: nothing where something else is in front of it.
float ShareInPicture(float3 position, out float2 place)
{
    float away;
    if (!PlaceInPicture(float4(position, 1.0), place, away))
        return 0.0;
    const float there = DistanceAt(int2(area.xy + place * area.zw));
    const float2 inside = saturate(min(place, 1.0 - place) / kPictureEdge);
    return abs(there - away) < 0.02 * away + 0.1 ? inside.x * inside.y : 0.0;
}

// Some light as the picture has it, before it falls onto a colour.
float3 Seen(float3 light)
{
    return IsNatural() ? ShownLight(light, meter.Load(int3(0, 0, 0)), natural) : light;
}

// As at the end of model.hlsl.
float3 Toned(float3 colour)
{
    if (tones & kExposes)
        return 1.5 * colour * tint.xyz / (colour * tint.xyz + 1.0);
    return tones & kTints ? colour * tint.xyz : colour;
}

float3 ColourOf(RayHit hit, float3 from, float3 direction, float spread, uint2 texel)
{
    const SurfaceHit there = LookAt(hit, direction, spread);
    const float3 position = from + direction * hit.distance + there.normal * (0.01 + 0.001 * hit.distance);
    float3 light = IsNatural() ? LightAround(position, there.normal) : AmbientOn(there.normal);
    const float facing = saturate(dot(sunDirection.xyz, there.normal));
    [branch]
    if (facing > 0.0)
        light += facing * SunReach(position, texel, 20) * SunColour();
    [loop]
    for (uint i = 0; i < lampCount; ++i)
        light += LampAt(lamps[i], position, there.normal);
    return Toned(there.colour * Seen(light) + there.glow);
}

// A colour with what's see-through on the way to it.
float3 ThroughPanes(float3 behind, float3 from, float3 direction, float farthest, float spread)
{
    float3 before = 0.0;
    float left = 1.0;
    RayHit pane = (RayHit)0;
    [loop]
    for (uint i = 0; i < kMostPanes; ++i)
    {
        if (!FindPane(from, direction, pane.distance, farthest, pane))
            break;
        const SurfaceHit there = LookAt(pane, direction, spread);
        before += Toned(there.colour * Seen(AmbientOn(there.normal)) + there.glow) * (left * there.shares.x);
        left *= there.shares.y;
    }
    return behind * left + before;
}

// The colour, and 0 where there's nothing at all.
float4 MirrorRay(float3 from, float3 direction, float spread, uint2 texel)
{
    float4 mirrored = 0.0;
    float farthest = kFarthestMirrored;
    float2 place = 0.0;
    RayHit hit;
    [branch]
    if (FindHit(from, direction, 0.0, farthest, kRayMaskSolid, hit))
    {
        farthest = hit.distance;
        const float share = ShareInPicture(from + direction * farthest, place);
        mirrored.w = 1.0;
        [branch]
        if (share < 1.0)
            mirrored.xyz = ColourOf(hit, from, direction, spread, texel);
        [branch]
        if (share > 0.0)
            mirrored.xyz = lerp(mirrored.xyz, PictureAt(place), share);
    }
    else
    {
        // The sky moves with the eye, so it's where a ray from there finds it.
        float away;
        const bool isSeen = PlaceInPicture(float4(direction, 0.0), place, away) &&
                            depths.Load(int3(Inside(int2(area.xy + place * area.zw)), 0)) <= 0.0;
        [branch]
        if (isSeen)
        {
            mirrored = float4(PictureAt(place), 1.0);
        }
        else if (FindHit(EyePosition(), direction, 0.0, kSkyDistance, kRayMaskSky, hit))
        {
            const SurfaceHit there = LookAt(hit, direction, spread);
            mirrored = float4(Toned(there.glow + there.colour), 1.0);
        }
    }

    return float4(ThroughPanes(mirrored.xyz, from, direction, farthest, spread), mirrored.w);
}

// The same for each frame, as nothing gathers these.
float2 Dither(float2 position)
{
    return frac(52.9829189 * frac(float2(dot(position, float2(0.06711056, 0.00583715)),
                                         dot(position + 31.7, float2(0.00583715, 0.06711056)))));
}

// In shiny surfaces: the colour times how much of it there is, and that, for reflections.hlsl's Blur and Mix.
float4 Mirror(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy);
    const float4 packed = shines.Load(int3(texel, 0));
    const Shine shine = UnpackShine(packed.xyz);
    const bool replaces = packed.w > 0.5; // the game's picture of the surroundings, which isn't there then
    const float away = mirrorDistances.Load(int3(texel, 0));
    [branch]
    if (shine.strength <= 0.0 || (away >= kMirrorFadeEnd && !replaces))
        return 0.0;
    const float3 here = WorldOf(texel, away);
    const float3 look = normalize(here - EyePosition());
    const float3 smooth = view[0].xyz * shine.normal.x + view[1].xyz * shine.normal.y - view[2].xyz * shine.normal.z;
    float3 normal = normalize(smooth + InDisc(smooth, (1.0 - shine.polish) * kRoughest, Dither(position.xy)));
    normal = normalize(normal - look * max(dot(normal, look) + 0.02, 0.0)); // one that looks away can't mirror
    const float3 from = here + smooth * (0.01 + 0.002 * away) - look * (0.002 * away);
    const float spread = texelAngle + (1.0 - shine.polish) * kRoughest;
    float4 mirrored = MirrorRay(from, reflect(look, normal), spread, uint2(texel));
    const float flatness = 1.0 - saturate(-dot(look, smooth));
    const float steep = flatness * flatness * flatness;
    const float mixed = lerp(kMixesHeadOn, 1.0, steep);
    if (replaces) // as much as the game had, from any side
        mirrored.w /= mixed;
    else
        mirrored.w *= lerp(kHeadOnShare, 1.0, steep) * lerp(kDullShare, 1.0, shine.polish) *
                      saturate((kMirrorFadeEnd - away) / (kMirrorFadeEnd - kMirrorFadeStart));
    const float brighter = IsNatural() && replaces ? kMetalShine : 1.0;
    return float4(mirrored.xyz * (mirrored.w * brighter), mirrored.w);
}

// In still water at that height, as seen from the eye: its waves only move where they read this picture.
float4 MirrorInWater(float4 position : SV_Position) : SV_Target0
{
    const float2 place = position.xy / waterSize;
    const float3 inEye = float3(float2(place.x * 2.0 - 1.0, 1.0 - place.y * 2.0) * projection.zw, -1.0);
    float3 direction = normalize(view[0].xyz * inEye.x + view[1].xyz * inEye.y + view[2].xyz * inEye.z);
    const float3 eye = EyePosition();
    const float reaches = (waterHeight - eye.y) / (abs(direction.y) < 1e-5 ? 1e-5 : direction.y);
    float3 from = float3(eye.x, 2.0 * waterHeight - eye.y, eye.z);
    direction.y = -direction.y;
    if (reaches > 0.0)
        from += direction * reaches;
    const float4 mirrored = MirrorRay(from, direction, projection.w * 2.0 / waterSize.y, uint2(position.xy));
    return float4(mirrored.w > 0.0 ? mirrored.xyz : kNoWaterPicture, 1.0);
}

// The exposure for how much light there is in all of the picture, which changes as slowly as an eye does.
static const float kAdapts = 0.5; // 1 would have dark places look as bright as others
static const float kLeastExposure = 0.6;
static const float kMostExposure = 2.8;

float Meter(float4 position : SV_Position) : SV_Target0
{
    const int2 kPlaces = int2(32, 18);
    float sum = 0.0;
    float weights = 1e-3;
    [loop]
    for (int i = 0; i < kPlaces.x * kPlaces.y; ++i)
    {
        const float2 place = (float2(i % kPlaces.x, i / kPlaces.x) + 0.5) / float2(kPlaces);
        const int3 texel = int3(Inside(int2(area.xy + place * area.zw)), 0);
        const float4 surface = surfaces.Load(texel);
        [branch]
        if (surface.z <= 0.0)
            continue;
        const float facing = saturate(dot(sunDirection.xyz, UnpackNormal(surface.xy)));
        const float light = Brightness(soft.Load(texel).xyz + SunColour() * (facing * sharp.Load(texel).x));
        const float2 aside = place * 2.0 - 1.0;
        const float weight = 1.0 - 0.35 * dot(aside, aside); // the middle counts more
        sum += log2(max(light, 1e-3)) * weight;
        weights += weight;
    }
    const float light = exp2(sum / weights) / lightAmount; // an eye would make up for what the options change
    const float wanted = clamp(pow(natural.exposure / light, kAdapts), kLeastExposure, kMostExposure);
    return adaptation < 1.0 ? lerp(meter.Load(int3(0, 0, 0)), wanted, adaptation) : wanted;
}

// In the first third what's soft, whose last number is what the models' shaders take of the game's light from everywhere.
// Then the distance and the shares of the sun and of the lamps, and last where the soft light leans to and the exposure.
float4 Join(float4 position : SV_Position) : SV_Target0
{
    int2 texel = int2(position.xy);
    if (texel.x < int(size.x))
        return soft.Load(int3(texel, 0)) * float4(1.0, 1.0, 1.0, effects & kRaysForBounce ? 0.0 : 1.0);
    texel.x -= int(size.x);
    if (texel.x < int(size.x))
        return float4(surfaces.Load(int3(texel, 0)).z, sharp.Load(int3(texel, 0)).xy, 0.0);
    texel.x -= int(size.x);
    const float4 surface = surfaces.Load(int3(texel, 0));
    const float exposure = meter.Load(int3(0, 0, 0));
    [branch]
    if (!IsNatural() || surface.z <= 0.0)
        return float4(0.0, 0.0, 0.0, exposure);
    float3 side;
    float3 other;
    SidesOf(UnpackNormal(surface.xy), side, other);
    const float4 light = soft.Load(int3(texel, 0));
    return float4((side * light.w + other * sharp.Load(int3(texel, 0)).w) / max(Brightness(light.xyz), 1e-3), exposure);
}

// ---- The overhaul's sunbeams: the light that the air gives back wherever the sun gets through to it. Air and SoftenAir
// are half the size of the rest, and have the distance in w.

static const uint kAirSteps = 4;
static const float kFarthestAir = 90.0;
static const float kAirDensity = 0.0003; // of the sun's light, for each metre
static const float kAirForward = 0.55;   // how much more of it goes on ahead than comes back
static const float kMostAir = 0.12;

float4 Air(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy) * 2;
    const bool isSky = depths.Load(int3(Inside(texel), 0)) <= 0.0;
    const float away = isSky ? kSkyDistance : DistanceAt(texel);
    if (!any(sunColour.xyz > 0.0))
        return float4(0.0, 0.0, 0.0, away);
    const float3 eye = EyePosition();
    const float3 ahead = WorldOf(Inside(texel), 1.0) - eye;
    const float3 direction = normalize(ahead);
    const float farthest = min(away * length(ahead), kFarthestAir);
    const float3 toSun = normalize(sunDirection.xyz);
    const float offset = Dither(position.xy).x;
    float reached = 0.0;
    [loop]
    for (uint i = 0; i < kAirSteps; ++i)
    {
        const float3 from = eye + direction * (farthest * (float(i) + offset) / float(kAirSteps));
        const float toEnd = dot(float4(from, 1.0), sunDepth) / max(-dot(sunDepth.xyz, toSun), 1e-6);
        reached += toEnd > 0.0 && IsBlocked(from, toSun, toEnd, kRayMaskCaster) ? 0.0 : 1.0;
    }
    const float g = kAirForward;
    const float phase = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * dot(direction, toSun), 1e-3), 1.5);
    const float amount = reached / float(kAirSteps) * farthest * kAirDensity * phase;
    return float4(SunColour() * (kMostAir * (1.0 - exp(-amount * meter.Load(int3(0, 0, 0)) / kMostAir))), away);
}

float4 SoftenAir(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy);
    const int2 last = Inside(int2(size)) / 2;
    const float4 here = soft.Load(int3(texel, 0));
    float3 sum = 0.0;
    float weights = 0.0;
    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        const int2 side = int2(i % 3, i / 3) - 1;
        const float4 there = soft.Load(int3(clamp(texel + side * step, int2(area.xy) / 2, last), 0));
        const float weight = (side.x ? 0.5 : 1.0) * (side.y ? 0.5 : 1.0) *
                             max(saturate(1.0 - abs(there.w - here.w) / (0.1 * here.w + 1.0)), 1e-3);
        sum += there.xyz * weight;
        weights += weight;
    }
    return float4(sum / weights, here.w);
}

// Is added to the scene.
float4 MixAir(float4 position : SV_Position) : SV_Target0
{
    const float2 place = position.xy * texelsPerPixel / float2((size + 1) / 2 * 2);
    return float4(Toned(soft.SampleLevel(pictureSampler, place, 0.0).xyz), 0.0);
}

// ---- The debug view, over the finished picture. Its numbers are render::RayView's.

static const uint kShowCorners = 1;
static const uint kShowSun = 2;
static const uint kShowLights = 3;
static const uint kShowBounce = 4;
static const uint kShowGlow = 5;
static const uint kShowReflections = 6;
static const uint kShowWater = 7;
static const uint kShowGlass = 8;
static const uint kShowSurfaces = 9;
static const uint kShowLighting = 11;
static const float kPlainColour = 0.5; // of all surfaces while only the light is shown
static const float kShownLight = 4.0; // times what it is, as it's too dim to look at alone

// All that a ray from the eye finds, with nothing of the picture in it.
float3 WorldSeenByRays(int2 texel)
{
    const float3 eye = EyePosition();
    const float3 direction = normalize(WorldOf(texel, 1.0) - eye);
    float3 colour = 0.0;
    float farthest = kFarthestMirrored;
    RayHit hit;
    [branch]
    if (FindHit(eye, direction, 0.0, farthest, kRayMaskSolid, hit))
    {
        farthest = hit.distance;
        colour = ColourOf(hit, eye, direction, texelAngle, uint2(texel));
    }
    else if (FindHit(eye, direction, 0.0, kSkyDistance, kRayMaskSky, hit))
    {
        const SurfaceHit there = LookAt(hit, direction, texelAngle);
        colour = Toned(there.glow + there.colour);
    }
    return ThroughPanes(colour, eye, direction, farthest, texelAngle);
}

// As model_lighting.hlsli puts them together, but without the game's light from everywhere.
float3 LightFromRays(int2 texel, float4 surface, float3 around, float2 reach)
{
    if (surface.z <= 0.0)
        return 0.0;
    const float3 position = WorldOf(texel, surface.z);
    const float3 normal = UnpackNormal(surface.xy);
    float3 light = around;
    if (effects & kRaysForSun)
        light += saturate(dot(sunDirection.xyz, normal)) * reach.x * SunColour();
    [loop]
    for (uint i = 0; i < lampCount && (effects & kRaysForLights); ++i)
        light += LampAt(lamps[i], position, normal) * reach.y;
    return Toned(Seen(light) * kPlainColour);
}

// soft is what Join made here.
float4 Show(float4 position : SV_Position) : SV_Target0
{
    const float2 place = position.xy * texelsPerPixel;
    const int2 texel = int2(place);
    const float4 around = soft.Load(int3(texel, 0));
    const float2 reach = soft.Load(int3(texel.x + int(size.x), texel.y, 0)).yz;
    const float4 surface = surfaces.Load(int3(texel, 0));
    float3 colour = 0.0;
    [branch]
    switch (shown)
    {
    case kShowCorners:
        colour = around.w;
        break;
    case kShowSun:
        colour = reach.x;
        break;
    case kShowLights:
        colour = reach.y;
        break;
    case kShowBounce:
    case kShowGlow:
        colour = around.xyz * kShownLight;
        break;
    case kShowReflections:
    case kShowWater:
    case kShowGlass:
    {
        const float4 mirrored = picture.SampleLevel(pictureSampler, place / float2(size), 0.0);
        colour = mirrored.w > 0.0 ? mirrored.xyz / mirrored.w : 0.0; // how strong it is doesn't show here
        break;
    }
    case kShowSurfaces:
        colour = surface.z > 0.0 ? UnpackNormal(surface.xy) * 0.5 + 0.5 : 0.0;
        break;
    case kShowLighting:
        colour = LightFromRays(texel, surface, around.xyz, reach);
        break;
    default:
        colour = WorldSeenByRays(texel);
        break;
    }
    return float4(colour, 1.0);
}
