#include "effects_vertex.hlsli"

// The hot air behind the engines: how strong it is gets drawn first, and then a pass bends the scene with that.

static const uint kViewRow = 192;
static const uint kProjectionRow = 196;
static const uint kViewProjectionRow = 200;

struct SpineInput
{
    float3 position : POSITION0;
    float3 axis : POSITION1;
    float2 corner : POSITION2; // how far along the axis, and across it on the screen
};

struct FinInput
{
    float3 position : POSITION0;
    float2 place : TEXCOORD0; // from -1 to 1
};

// It gets weaker right in front of the eye.
float NearFade(float4 clip)
{
    return saturate((1.0 - clip.z / clip.w) * 10.0 + 0.4);
}

VertexOutput HeatHazeSpine(SpineInput input)
{
    const float3 axis = mul((float3x3)Rows3(kViewRow), input.axis);
    float3 position = Moved(kViewRow, input.position) + axis * input.corner.x;
    position.xy += normalize(float2(-axis.y, axis.x)) * input.corner.y;
    const float4 clip = Projected(kProjectionRow, position);

    VertexOutput output = (VertexOutput)0;
    Place(output, clip);
    output.texcoord0.xy = input.corner > 0.0 ? 1.0 : -1.0;
    output.texcoord0.z = NearFade(clip);
    return output;
}

VertexOutput HeatHazeFin(FinInput input)
{
    const float4 clip = Projected(kViewProjectionRow, input.position);

    VertexOutput output = (VertexOutput)0;
    Place(output, clip);
    output.texcoord0.xy = input.place;
    output.texcoord0.z = NearFade(clip);
    return output;
}

VertexOutput HeatHazePass(ScreenInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(input.position, 1.0, 1.0));
    output.texcoord0.xy = TextureCoordinates(input.position);
    return output;
}
