#ifndef DENUT_RAY_SCENE_HLSLI
#define DENUT_RAY_SCENE_HLSLI

// The scene that rays go through, and what the surfaces are like that they hit. src/render/backend_d3d12.cpp binds all
// of it but the sampler, and src/render/ray_instance.h says what everything here is.
static const uint kRayMaskSolid = 1;
static const uint kRayMaskCaster = 2;
static const uint kRayMaskSky = 4;
static const uint kRayMaskSeeThrough = 8;
static const uint kSeeThroughByOpacity = 1;
static const uint kSeeThroughCovers = 2;
static const uint kNoRayNumber = 0xFF;
static const uint kRayReadIsPainted = 0x10000;
static const float kMarkedFully = 5.0; // render/ray_surface.cpp's
static const uint kVerticesPlace = 10; // in a model's table, behind its textures
static const uint kIndicesPlace = 11;

struct RayPart
{
    float3 scale;
    uint read;
    float3 number;
    uint place;
    float4 across;
    float4 down;
};

struct RaySurface
{
    RayPart colour;
    RayPart glow;
    RayPart opacity;
    uint stride;
    uint wholeFloats;
    uint colours;
    uint copies;
    uint table;
    uint bent;
    uint indexSize;
    float alphaReference;
    float shine;
    float cover;
    uint isAimed;
    float marked;
};

RaytracingAccelerationStructure rayScene : register(t0, space1);
StructuredBuffer<RaySurface> raySurfaces : register(t1, space1);
ByteAddressBuffer bentPositions : register(t2, space1);
Texture2D<float4> modelTextures[] : register(t0, space2);
ByteAddressBuffer modelBuffers[] : register(t0, space3);
SamplerState raySampler : register(s0);

struct RayHit
{
    float distance;
    uint surface;
    uint primitive;
    float2 between; // the second and the third corner's shares
    float3x4 toWorld;
};

// Of a triangle's corners, which vertices they are.
uint3 CornersOf(RaySurface surface, uint primitive)
{
    const ByteAddressBuffer indices = modelBuffers[NonUniformResourceIndex(surface.table + kIndicesPlace)];
    uint3 corners;
    if (surface.indexSize == 4)
    {
        corners = indices.Load3(primitive * 12);
    }
    else
    {
        const uint at = primitive * 6;
        const uint2 words = indices.Load2(at & ~3u);
        corners = at & 2 ? uint3(words.x >> 16, words.y & 0xFFFF, words.y >> 16)
                         : uint3(words.x & 0xFFFF, words.x >> 16, words.y & 0xFFFF);
    }
    return corners / surface.copies;
}

float3 PositionOfCorner(RaySurface surface, uint corner)
{
    if (surface.bent != 0xFFFFFFFF)
        return asfloat(bentPositions.Load3(surface.bent + corner * 12));
    const ByteAddressBuffer vertices = modelBuffers[NonUniformResourceIndex(surface.table + kVerticesPlace)];
    const uint3 words = vertices.Load3(corner * surface.stride);
    return surface.wholeFloats ? asfloat(words) : f16tof32(uint3(words.x & 0xFFFF, words.x >> 16, words.y & 0xFFFF));
}

float2 PlaceOfCorner(RaySurface surface, RayPart part, uint corner)
{
    const ByteAddressBuffer vertices = modelBuffers[NonUniformResourceIndex(surface.table + kVerticesPlace)];
    const uint word = vertices.Load(corner * surface.stride + (part.place & 0xFF));
    const float3 place = float3(f16tof32(uint2(word & 0xFFFF, word >> 16)), 1.0);
    return float2(dot(place, part.across.xyz), dot(place, part.down.xyz));
}

float4 ColourOfCorner(RaySurface surface, uint corner)
{
    const ByteAddressBuffer vertices = modelBuffers[NonUniformResourceIndex(surface.table + kVerticesPlace)];
    const uint word = vertices.Load(corner * surface.stride + surface.colours);
    return float4(word >> uint4(0, 8, 16, 24) & 0xFF) / 255.0;
}

float3 Picked(float4 value, uint swizzle)
{
    return float3(value[swizzle & 3], value[swizzle >> 2 & 3], value[swizzle >> 4 & 3]);
}

// width is that of what the ray stands for there, over the size of the triangle: it's how much of the texture that covers.
float3 ValueOf(RaySurface surface, RayPart part, uint3 corners, float3 shares, float width)
{
    float3 value = part.number;
    [branch]
    if ((part.read & 0xFF) != kNoRayNumber)
    {
        const float2 first = PlaceOfCorner(surface, part, corners.x);
        const float2 second = PlaceOfCorner(surface, part, corners.y);
        const float2 third = PlaceOfCorner(surface, part, corners.z);
        const float2 place = first * shares.x + second * shares.y + third * shares.z;
        const uint number = surface.table + (part.read & 0xFF);
        float2 size;
        modelTextures[NonUniformResourceIndex(number)].GetDimensions(size.x, size.y);
        const float2 across = (second - first) * size;
        const float2 down = (third - first) * size;
        const float texels = abs(across.x * down.y - across.y * down.x);
        const float level = 0.5 * log2(max(texels * width * width, 1.0));
        const float4 read = modelTextures[NonUniformResourceIndex(number)].SampleLevel(raySampler, place, level);
        value += part.scale * Picked(read, part.read >> 8);
    }
    [branch]
    if (part.read & kRayReadIsPainted)
    {
        const float4 paint = ColourOfCorner(surface, corners.x) * shares.x + ColourOfCorner(surface, corners.y) * shares.y +
                             ColourOfCorner(surface, corners.z) * shares.z;
        value *= Picked(paint, part.read >> 17);
    }
    return value;
}

// Whether a surface with holes is there.
bool IsSolidAt(uint surfaceNumber, uint primitive, float2 between)
{
    const RaySurface surface = raySurfaces[surfaceNumber];
    const float3 shares = float3(1.0 - between.x - between.y, between);
    return ValueOf(surface, surface.opacity, CornersOf(surface, primitive), shares, 0.0).x >= surface.alphaReference;
}

// Whether something keeps a light away. As in the game's shadow maps, that's only what shows its front to the light,
// unless it's told to take what shows that to where the ray starts.
bool IsBlocked(float3 from, float3 direction, float farthest, uint mask,
               uint culled = RAY_FLAG_CULL_FRONT_FACING_TRIANGLES)
{
    RayDesc ray;
    ray.Origin = from;
    ray.TMin = 0.0;
    ray.Direction = direction;
    ray.TMax = farthest;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    query.TraceRayInline(rayScene, culled, mask, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            IsSolidAt(query.CandidateInstanceID(), query.CandidatePrimitiveIndex(), query.CandidateTriangleBarycentrics()))
            query.CommitNonOpaqueTriangleHit();
    }
    return query.CommittedStatus() != COMMITTED_NOTHING;
}

bool FindHit(float3 from, float3 direction, float nearest, float farthest, uint mask, out RayHit hit)
{
    RayDesc ray;
    ray.Origin = from;
    ray.TMin = nearest;
    ray.Direction = direction;
    ray.TMax = farthest;
    RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_CULL_BACK_FACING_TRIANGLES> query;
    query.TraceRayInline(rayScene, RAY_FLAG_NONE, mask, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            IsSolidAt(query.CandidateInstanceID(), query.CandidatePrimitiveIndex(), query.CandidateTriangleBarycentrics()))
            query.CommitNonOpaqueTriangleHit();
    }
    hit = (RayHit)0;
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        return false;
    hit.distance = query.CommittedRayT();
    hit.surface = query.CommittedInstanceID();
    hit.primitive = query.CommittedPrimitiveIndex();
    hit.between = query.CommittedTriangleBarycentrics();
    hit.toWorld = query.CommittedObjectToWorld3x4();
    return true;
}

struct SurfaceHit
{
    float3 normal; // towards where the ray came from
    float3 colour;
    float3 glow;
    float2 shares; // for something see-through: of its own colours, and of what's behind it
    bool isAimed;  // rays are aimed at it
};

// spread is how wide the ray gets with each metre.
SurfaceHit LookAt(RayHit hit, float3 direction, float spread)
{
    const RaySurface surface = raySurfaces[hit.surface];
    const uint3 corners = CornersOf(surface, hit.primitive);
    const float3 shares = float3(1.0 - hit.between.x - hit.between.y, hit.between);
    const float3 first = PositionOfCorner(surface, corners.x);
    const float3 across = mul((float3x3)hit.toWorld, PositionOfCorner(surface, corners.y) - first);
    const float3 down = mul((float3x3)hit.toWorld, PositionOfCorner(surface, corners.z) - first);
    const float3 slope = cross(across, down);
    const float area = max(length(slope), 1e-12);
    const float width = spread * hit.distance * rsqrt(area);

    SurfaceHit found;
    found.normal = slope / area;
    if (dot(found.normal, direction) > 0.0)
        found.normal = -found.normal;
    found.colour = saturate(ValueOf(surface, surface.colour, corners, shares, width));
    found.glow = max(ValueOf(surface, surface.glow, corners, shares, width), 0.0);
    [branch]
    if (surface.marked > 0.0)
    {
        const float mark = ValueOf(surface, surface.opacity, corners, shares, width).x;
        found.glow = lerp(found.glow, max(found.glow, found.colour), saturate(mark * kMarkedFully));
    }
    found.isAimed = surface.isAimed != 0;
    found.shares = float2(1.0, 0.0);
    [branch]
    if (surface.alphaReference < 0.0)
    {
        const uint kind = uint(-0.5 - surface.alphaReference);
        const float opacity = saturate(ValueOf(surface, surface.opacity, corners, shares, width).x);
        found.shares.x = kind & kSeeThroughByOpacity ? opacity : 1.0;
        found.shares.y = kind & kSeeThroughCovers ? 1.0 - opacity : 1.0;
    }
    return found;
}

#endif
