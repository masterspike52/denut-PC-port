#include "effects_vertex.hlsli"

static const uint kScreenRow = 192;

// Shapes that only have a place: the debug meshes and the hulls around the volume clouds.
VertexOutput Position(PositionInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, Projected(kScreenRow, input.position));
    return output;
}
