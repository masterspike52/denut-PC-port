#include "effects_vertex.hlsli"

// The square around a propeller in which the scene is blurred.

static const uint kWorldRow = 192;
static const uint kViewProjectionRow = 196;

VertexOutput PropellerBlur(ScreenInput input)
{
    const float3 inWorld = Moved(kWorldRow, float3(input.position, 0.0));

    VertexOutput output = (VertexOutput)0;
    Place(output, Projected(kViewProjectionRow, inWorld));
    output.texcoord0.xy = TextureCoordinates(input.position);
    return output;
}
