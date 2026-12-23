#include "memory.hlsli"
#include "water_grid.hlsli"

// How finely the edges of the simulated grid's quads are cut, by their lengths on the screen.

static const uint kClipRow = 32;
static const float kMostPieces = 15.0;
static const float kFarOff = 2.0;    // on the screen, whose edges are at 1
static const float kBehind = -5.0;   // of 1 / w
static const float2 kCorners[4] = {float2(0.0, 0.0), float2(1.0, 0.0), float2(1.0, 1.0), float2(0.0, 1.0)};

static float2 piecesPerLength = c[60].xy;
static float4 waterArea = c[62]; // on the texture
static float4 placeOffsets = c[63];
static float2 fineMiddle = c[192].xy; // on the ground
static float2 fineReach = c[192].zw;
static float finenessFalloff = c[193].x;

Texture2D<float4> heights : register(t16);
SamplerState heightSampler_linear_t16 : register(s0);

RWByteAddressBuffer memory61 : register(u4);

struct Quad
{
    float2 ground[4];
    float4 places[4]; // on the fine map, then on the coarse one
    float2 screen[4];
    float inverseDepths[4];
};

Quad QuadAt(uint number, bool isCoarse)
{
    Quad quad;
    const float2 cell = CellAt(float(number));
    const float4x4 toClip = Rows4(kClipRow);
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        quad.ground[i] = OnGround(cell) + kCorners[i] * gridToGround.xy;
        quad.places[i] = cell.xyxy * gridToTexture + placeOffsets + kCorners[i].xyxy * gridToTexture;
        const float2 place = isCoarse ? quad.places[i].zw : quad.places[i].xy;
        const float height = InWorld(HeightAt(heights, heightSampler_linear_t16, 16, place));
        const float4 clip = mul(toClip, float4(quad.ground[i].x, height, quad.ground[i].y, 1.0));
        quad.inverseDepths[i] = 1.0 / clip.w;
        quad.screen[i] = clip.xy * quad.inverseDepths[i];
    }
    return quad;
}

float4 PiecesOf(Quad quad)
{
    float4 pieces;
    [unroll]
    for (uint i = 0; i < 4; ++i)
        pieces[i] = length((quad.screen[(i + 1) % 4] - quad.screen[i]) * piecesPerLength);
    return pieces;
}

VertexOutput Finish(uint number, float4 pieces)
{
    VertexOutput output = (VertexOutput)0;
    Export(memory61, c[61], number, pieces);
    Place(output, pieces);
    return output;
}

// Edges that leave the area with water aren't cut.
VertexOutput FineEdges(uint id : SV_VertexID)
{
    const uint number = id + baseVertex;
    const Quad quad = QuadAt(number, false);
    float4 pieces = clamp(PiecesOf(quad), 1.0, kMostPieces);
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const float2 from = quad.places[i].xy;
        const float2 to = quad.places[(i + 1) % 4].xy;
        if (any(from < waterArea.xy) || any(from > waterArea.zw) || any(to < waterArea.xy) || any(to > waterArea.zw))
            pieces[i] = 1.0;
    }
    return Finish(number, pieces);
}

// Whether all four are far off the same side of the screen, or behind the eye.
bool IsOutOfSight(Quad quad)
{
    bool2 isBelow = true;
    bool2 isAbove = true;
    bool isBehind = true;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        isBelow = isBelow && quad.screen[i] < -kFarOff;
        isAbove = isAbove && quad.screen[i] >= kFarOff;
        isBehind = isBehind && quad.inverseDepths[i] <= kBehind;
    }
    return any(isBelow) || any(isAbove) || isBehind;
}

// Next to the fine grid the edges have as many pieces as they can.
VertexOutput CoarseEdges(uint id : SV_VertexID)
{
    const uint number = id + baseVertex;
    const Quad quad = QuadAt(number, true);
    float4 fromFine;
    uint i;
    [unroll]
    for (i = 0; i < 4; ++i)
    {
        const float2 away = abs(quad.ground[i] - fineMiddle) - fineReach;
        fromFine[i] = max(away.x, away.y);
    }

    float4 pieces = PiecesOf(quad) + saturate(2.0 - max(fromFine, fromFine.yzwx) * finenessFalloff) * kMostPieces;
    if (any(fromFine <= 0.0))
        pieces = kMostPieces;
    pieces = clamp(pieces, 1.0, kMostPieces);
    if (IsOutOfSight(quad))
        pieces = 1.0;
    return Finish(number, pieces);
}
