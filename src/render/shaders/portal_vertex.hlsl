#include "effects_vertex.hlsli"

// The surface of a portal, which shows where it leads.

static const uint kWorldRow = 192;
static const uint kViewProjectionRow = 196;

struct PortalInput
{
    float3 position : POSITION0;
    float2 place : TEXCOORD0;
};

VertexOutput Portal(PortalInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, Projected(kViewProjectionRow, Moved(kWorldRow, input.position)));
    output.texcoord0.xy = input.place;
    output.texcoord0.zw = input.place * 2.0 - 1.0;
    return output;
}
