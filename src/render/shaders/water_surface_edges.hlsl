#include "memory.hlsli"
#include "water_surface.hlsli"

// How finely the edges of the levels' water are cut, which these write for the tessellator before the water is drawn.

static const float kMostPieces = 16.0;
static const float kFinestWithin = 60.0; // of the eye
static const float kSheetEdge = 30.0;

static float2 screenScale = c[225].xy;  // makes the screen larger, so that quads just beside it count too
static float currentFade = c[226].x;    // -1 without a current
static float currentPerDistance = c[226].y;
static float2 currentCentre = c[227].xy;
static float currentReachSquared = c[227].z;
static float hasCurrent = c[227].w;
static float piecesPerLength = c[253].w;

Texture2D<float4> holeMask : register(t5);
SamplerState holeSampler_linear_miplinear : register(s5);

RWByteAddressBuffer memory255 : register(u4);

struct QuadCorners
{
    float3 position0 : POSITION0;
    float3 position1 : POSITION1;
    float3 position2 : POSITION2;
    float3 position3 : POSITION3;
};

struct TriangleCorners
{
    float3 position0 : POSITION0;
    float3 position1 : POSITION1;
    float3 position2 : POSITION2;
};

struct Corner
{
    float3 world;
    float2 screen;
    bool isInFront;
};

Corner CornerAt(float3 world)
{
    Corner corner;
    const float4 clip = mul(Rows4(kClipRow), float4(world, 1.0));
    corner.world = world;
    corner.screen = clip.xy / clip.w;
    corner.isInFront = clip.z >= 0.0;
    return corner;
}

float PiecesOf(Corner from, Corner to, bool isVisible)
{
    if (distance((from.world + to.world) * 0.5, eye) < kFinestWithin)
        return kMostPieces;
    if (!isVisible || !(from.isInFront || to.isInFront))
        return 0.0;
    return distance(from.screen, to.screen) * piecesPerLength;
}

float HoleAt(float3 position)
{
    return Arranged(holeMask.SampleLevel(holeSampler_linear_miplinear, OnSheet(position), 0.0), 5).z;
}

VertexOutput SheetEdges(QuadCorners input, uint id : SV_VertexID)
{
    // Once around the quad.
    const float3 around[4] = {input.position0, input.position1, input.position3, input.position2};
    Corner corners[4];
    float holes[4];
    bool isOnScreen = false;
    uint i;
    [unroll]
    for (i = 0; i < 4; ++i)
    {
        corners[i] = CornerAt(PulledToEye(around[i], kSheetEdge));
        holes[i] = HoleAt(corners[i].world);
        isOnScreen = isOnScreen || all(abs(corners[i].screen * screenScale.x + screenScale.y) <= 1.0);
    }
    const bool isVisible = isOnScreen && (holes[0] + holes[1]) * holes[2] + holes[3] == 0.0;

    float4 pieces;
    float4 fromCurrent; // squared
    [unroll]
    for (i = 0; i < 4; ++i)
    {
        const Corner next = corners[(i + 1) % 4];
        pieces[i] = PiecesOf(corners[i], next, isVisible);
        const float2 away = (corners[i].world.xz + next.world.xz) * 0.5 - currentCentre;
        fromCurrent[i] = dot(away, away);
    }

    // The ring of waves that a current makes needs fine edges as well.
    if (any((fromCurrent - currentReachSquared) * hasCurrent < 0.0))
        pieces = lerp(pieces, kMostPieces, saturate(saturate(sqrt(fromCurrent) * currentPerDistance) + currentFade));

    Export(memory255, c[255], id + baseVertex, pieces);
    VertexOutput output = (VertexOutput)0;
    return output;
}

VertexOutput GridEdges(TriangleCorners input, uint id : SV_VertexID)
{
    const Corner corners[3] = {CornerAt(input.position0), CornerAt(input.position1), CornerAt(input.position2)};
    const bool isVisible = all(abs(corners[0].screen) <= 1.0) || all(abs(corners[1].screen) <= 1.0) ||
                           all(abs(corners[2].screen) <= 1.0);
    [unroll]
    for (uint i = 0; i < 3; ++i)
        Export(memory255, c[255], (id + baseVertex) * 3 + i, PiecesOf(corners[i], corners[(i + 1) % 3], isVisible));

    VertexOutput output = (VertexOutput)0;
    return output;
}
