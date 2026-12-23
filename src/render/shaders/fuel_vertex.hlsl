#include "effects_vertex.hlsli"

// The fuel in a vehicle's tank.

static const uint kViewProjectionRow = 192;
static const uint kWorldRow = 196;

VertexOutput Fuel(PositionInput input)
{
    const float3 inWorld = Moved(kWorldRow, input.position);

    VertexOutput output = (VertexOutput)0;
    Place(output, Projected(kViewProjectionRow, inWorld));
    output.texcoord0.xyz = inWorld;
    return output;
}
