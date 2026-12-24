#include "effects_vertex.hlsli"

// The square that a ball is drawn in: an orb, an energy shield or an electromagnetic pulse.

static const uint kProjectionRow = 192;

static float4 centreInView = c[196];
static float halfSize = c[197].x;

VertexOutput Orb(ScreenInput input)
{
    const float4 inView = float4(input.position, 0.0, 0.0) * halfSize + centreInView;
    const float4 clip = mul(Rows4(kProjectionRow), inView);

    VertexOutput output = (VertexOutput)0;
    Place(output, clip);
    output.texcoord0.xy = input.position * float2(1.0, -1.0);
    output.texcoord0.zw = ScreenCoordinates(ToPicture(clip));
    return output;
}
