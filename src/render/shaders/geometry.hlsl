#include "vertex.hlsli"

// What PCs don't draw: points with a size, and rectangles of three corners. They come after any of the vertex shaders.

struct SizedVertex
{
    VertexOutput vertex;
    float pointSize : POINTSIZE;
};

struct CulledVertex
{
    VertexOutput vertex;
    float cullDistance : SV_CullDistance;
};

// VertexOutput as pixel shaders get it, with what they can ask about a point.
struct Corner
{
    float4 texcoord0 : TEXCOORD0;
    float4 texcoord1 : TEXCOORD1;
    float4 texcoord2 : TEXCOORD2;
    float4 texcoord3 : TEXCOORD3;
    float4 texcoord4 : TEXCOORD4;
    float4 texcoord5 : TEXCOORD5;
    float4 texcoord6 : TEXCOORD6;
    float4 texcoord7 : TEXCOORD7;
    float4 texcoord8 : TEXCOORD8;
    float4 texcoord9 : TEXCOORD9;
    float4 colour0 : COLOR0;
    float4 colour1 : COLOR1;
    float4 normal0 : NORMAL0;
    float4 normal1 : NORMAL1;
    float4 normal2 : NORMAL2;
    float4 tangent0 : TANGENT0;
    float4 binormal0 : BINORMAL0;
    float4 position : SV_Position;
    float2 pointCoordinates : POINTCOORD;
    float clipDistance : SV_ClipDistance;
};

Corner CornerOf(VertexOutput vertex)
{
    Corner corner;
    corner.texcoord0 = vertex.texcoord0;
    corner.texcoord1 = vertex.texcoord1;
    corner.texcoord2 = vertex.texcoord2;
    corner.texcoord3 = vertex.texcoord3;
    corner.texcoord4 = vertex.texcoord4;
    corner.texcoord5 = vertex.texcoord5;
    corner.texcoord6 = vertex.texcoord6;
    corner.texcoord7 = vertex.texcoord7;
    corner.texcoord8 = vertex.texcoord8;
    corner.texcoord9 = vertex.texcoord9;
    corner.colour0 = vertex.colour0;
    corner.colour1 = vertex.colour1;
    corner.normal0 = vertex.normal0;
    corner.normal1 = vertex.normal1;
    corner.normal2 = vertex.normal2;
    corner.tangent0 = vertex.tangent0;
    corner.binormal0 = vertex.binormal0;
    corner.position = vertex.position;
    corner.pointCoordinates = 0.0;
    corner.clipDistance = vertex.clipDistance;
    return corner;
}

// Across the edge from b to c, as far as a is on its own side.
Corner Opposite(Corner a, Corner b, Corner c)
{
    Corner d;
    d.texcoord0 = b.texcoord0 + c.texcoord0 - a.texcoord0;
    d.texcoord1 = b.texcoord1 + c.texcoord1 - a.texcoord1;
    d.texcoord2 = b.texcoord2 + c.texcoord2 - a.texcoord2;
    d.texcoord3 = b.texcoord3 + c.texcoord3 - a.texcoord3;
    d.texcoord4 = b.texcoord4 + c.texcoord4 - a.texcoord4;
    d.texcoord5 = b.texcoord5 + c.texcoord5 - a.texcoord5;
    d.texcoord6 = b.texcoord6 + c.texcoord6 - a.texcoord6;
    d.texcoord7 = b.texcoord7 + c.texcoord7 - a.texcoord7;
    d.texcoord8 = b.texcoord8 + c.texcoord8 - a.texcoord8;
    d.texcoord9 = b.texcoord9 + c.texcoord9 - a.texcoord9;
    d.colour0 = b.colour0 + c.colour0 - a.colour0;
    d.colour1 = b.colour1 + c.colour1 - a.colour1;
    d.normal0 = b.normal0 + c.normal0 - a.normal0;
    d.normal1 = b.normal1 + c.normal1 - a.normal1;
    d.normal2 = b.normal2 + c.normal2 - a.normal2;
    d.tangent0 = b.tangent0 + c.tangent0 - a.tangent0;
    d.binormal0 = b.binormal0 + c.binormal0 - a.binormal0;
    d.position = b.position + c.position - a.position;
    d.pointCoordinates = 0.0;
    d.clipDistance = b.clipDistance + c.clipDistance - a.clipDistance;
    return d;
}

void AddPoint(VertexOutput vertex, float size, inout TriangleStream<Corner> corners)
{
    Corner corner = CornerOf(vertex);
    for (uint i = 0; i < 4; ++i)
    {
        corner.pointCoordinates = float2(i & 1, i >> 1);
        corner.position.xy = vertex.position.xy + (corner.pointCoordinates - 0.5) * float2(1.0, -1.0) * pixelScale *
                                                      size * vertex.position.w;
        corners.Append(corner);
    }
}

[maxvertexcount(4)]
void Points(point VertexOutput input[1], inout TriangleStream<Corner> corners)
{
    AddPoint(input[0], 1.0, corners);
}

[maxvertexcount(4)]
void SizedPoints(point SizedVertex input[1], inout TriangleStream<Corner> corners)
{
    AddPoint(input[0].vertex, clamp(input[0].pointSize, 1.0, greatestPointSize), corners);
}

// The fourth corner is across the longest edge from the one that isn't on it.
void AddRectangle(VertexOutput vertices[3], inout TriangleStream<Corner> corners)
{
    const float2 place0 = vertices[0].position.xy / vertices[0].position.w;
    const float2 place1 = vertices[1].position.xy / vertices[1].position.w;
    const float2 place2 = vertices[2].position.xy / vertices[2].position.w;
    const float3 edges = float3(dot(place1 - place2, place1 - place2), dot(place2 - place0, place2 - place0),
                                dot(place0 - place1, place0 - place1));
    const uint corner = edges.x >= edges.y && edges.x >= edges.z ? 0 : edges.y >= edges.z ? 1 : 2;
    const Corner a = CornerOf(vertices[corner]);
    const Corner b = CornerOf(vertices[(corner + 1) % 3]);
    const Corner c = CornerOf(vertices[(corner + 2) % 3]);
    corners.Append(a);
    corners.Append(b);
    corners.Append(c);
    corners.Append(Opposite(a, b, c));
}

[maxvertexcount(4)]
void Rectangles(triangle VertexOutput input[3], inout TriangleStream<Corner> corners)
{
    AddRectangle(input, corners);
}

[maxvertexcount(4)]
void CulledRectangles(triangle CulledVertex input[3], inout TriangleStream<Corner> corners)
{
    if (max(input[0].cullDistance, max(input[1].cullDistance, input[2].cullDistance)) < 0.0)
        return;
    VertexOutput vertices[3] = {input[0].vertex, input[1].vertex, input[2].vertex};
    AddRectangle(vertices, corners);
}
