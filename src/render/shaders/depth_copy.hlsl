// How backend_d3d11.cpp copies parts of depth textures: the depth at once, then the stencil a bit at a time.
Texture2DArray<float> depthMap : register(t0);
Texture2DArray<uint2> stencilMap : register(t1);

cbuffer DepthCopyConstants : register(b0)
{
    int2 offset;
    uint stencilBit;
};

float4 CopyVertex(uint number : SV_VertexID) : SV_Position
{
    return float4(number == 1 ? 3.0 : -1.0, number == 2 ? -3.0 : 1.0, 0.0, 1.0);
}

float CopyDepth(float4 position : SV_Position) : SV_Depth
{
    return depthMap.Load(int4(int2(position.xy) + offset, 0, 0));
}

void CopyStencil(float4 position : SV_Position)
{
    if ((stencilMap.Load(int4(int2(position.xy) + offset, 0, 0)).y & stencilBit) == 0)
        discard;
}
