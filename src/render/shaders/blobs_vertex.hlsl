#include "effects_vertex.hlsli"

// Blobs of liquid: balls are drawn into a small picture, which is then combined with the scene.

static float4 screenRowX = c[192];
static float4 screenRowY = c[193];
static float4 viewDepthRow = c[194];
static float4 screenRowW = c[195];
static float4 projectionRowX = c[196];
static float4 projectionRowY = c[197];
static float2 depthTerms = c[198].xy; // the projection's for z, and below those for w
static float time = c[198].z;
static float shrinkStart = c[198].w; // the share of its life after which a ball gets smaller
static float2 divisorTerms = c[199].xy;

struct BallInput
{
    float4 position : POSITION0; // w is the size
    float2 corner : POSITION1;   // from -2 to 2
    float2 life : TEXCOORD0;     // when it starts and ends
};

struct SquareInput
{
    float2 position : POSITION0;
    float2 place : TEXCOORD0;
};

VertexOutput BlobsBall(BallInput input)
{
    VertexOutput output = (VertexOutput)0;
    if (input.life.y <= time)
    {
        Place(output, float4(0.0, 0.0, 0.0, 1.0));
        return output;
    }

    const float age = saturate((time - input.life.x) / (input.life.y - input.life.x));
    float size = input.position.w;
    if (age > shrinkStart)
        size *= 1.0 - saturate((age - shrinkStart) / saturate(1.0 - shrinkStart));

    const float4 centre = float4(input.position.xyz, 1.0);
    const float w = dot(centre, screenRowW);
    const float4 across = float4(size, size, 0.0, 1.0);
    const float2 reach = float2(dot(across, projectionRowX), dot(across, projectionRowY));
    const float2 onScreen = float2(dot(centre, screenRowX), dot(centre, screenRowY)) + reach * input.corner * 0.5;

    // Its depth is that of its front, a little nearer to the eye.
    const float viewDepth = dot(centre, viewDepthRow) + size + 0.5;
    const float depth = (depthTerms.x * viewDepth + depthTerms.y) / (divisorTerms.x * viewDepth + divisorTerms.y);

    const float3 position = float3(onScreen / w, depth);
    Place(output, float4(position, 1.0));
    output.texcoord0 = float4(input.corner, 0.0, 1.0);
    output.texcoord1.xyz = float3(TextureCoordinates(position.xy), position.z);
    return output;
}

// A picture as it is, wherever the square is. The debug pictures and particle bars use it too.
VertexOutput BlobsRestore(SquareInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(input.position, 0.0, 1.0));
    output.texcoord0.xy = input.place;
    return output;
}

VertexOutput BlobsCombine(SquareInput input)
{
    VertexOutput output = BlobsRestore(input);
    output.texcoord1.xyz = float3(-input.position, 1.0); // to the eye, about
    return output;
}
