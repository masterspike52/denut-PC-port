#ifndef DENUT_WATER_PATCHES_HLSLI
#define DENUT_WATER_PATCHES_HLSLI

#include "vertex.hlsli"

// What the tessellator gives for a vertex inside of a quad.
struct QuadInput
{
    float3 numberAndPlace : REGISTER0;
    float corner : REGISTER1; // which of the four the place is counted from
};

struct TriangleInput
{
    float3 weights : REGISTER0; // of its third corner, its second and its first
    float number : REGISTER1;
};

struct PatchOutput
{
    VertexOutput vertex;
    float cullDistance : SV_CullDistance;
};

// Where in the quad the vertex is, from 0 to 1 both ways.
float2 PlaceInQuad(QuadInput input)
{
    float2 place = input.numberAndPlace.yz;
    if (input.corner == 1.0 || input.corner == 2.0)
        place.x = 1.0 - place.x;
    if (input.corner == 2.0 || input.corner == 3.0)
        place.y = 1.0 - place.y;
    return place;
}

#endif
