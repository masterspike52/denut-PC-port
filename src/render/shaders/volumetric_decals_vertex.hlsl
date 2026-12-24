#include "effects_vertex.hlsli"

// The cubes in which ripples and scorch marks are drawn on whatever of the scene is inside.

static const uint kScreenRow = 192;
static const uint kWorldRow = 196;

float4 CubeOnScreen(float3 position)
{
    return Projected(kScreenRow, Moved(kWorldRow, position));
}

VertexOutput VolumetricDecalCull(PositionInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, CubeOnScreen(input.position));
    return output;
}

VertexOutput VolumetricDecalRender(PositionInput input)
{
    const float4 clip = CubeOnScreen(input.position);

    VertexOutput output = (VertexOutput)0;
    Place(output, clip);
    const float4 shown = ToPicture(clip);
    output.texcoord0.xyz = float3(ScreenCoordinates(shown) * shown.w, shown.w);
    return output;
}
