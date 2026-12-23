#include "vertex.hlsli"

// The arrows at the screen's edges that point to things, and the icons in them.

static float2 size = c[192].xy;
static float turn = c[192].z; // of a whole one, 0.5 for none
static float aspect = c[192].w;
static float2 place = c[193].xy; // from -1 to 1 over the screen

struct ArrowInput
{
    float2 position : POSITION0;
    float2 coordinates : TEXCOORD0;
};

VertexOutput IndicatorArrow(ArrowInput input)
{
    static const float kTwoPi = 6.2831855;
    float sine, cosine;
    sincos((frac(turn) - 0.5) * kTwoPi, sine, cosine);
    float2 corner = mul(float2x2(cosine, sine, -sine, cosine), input.position * size);
    corner.y *= aspect;

    VertexOutput output = (VertexOutput)0;
    Place(output, float4(corner + place, 0.0, 1.0));
    output.texcoord0.xy = input.coordinates;
    return output;
}
