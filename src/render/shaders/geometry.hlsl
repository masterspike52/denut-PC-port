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
    float4 texcoords[10] : TEXCOORD0;
    float4 colours[2] : COLOR0;
    float4 normals[3] : NORMAL0;
    float4 tangent : TANGENT0;
    float4 binormal : BINORMAL0;
    float4 position : SV_Position;
    float2 pointCoordinates : POINTCOORD;
    float clipDistance : SV_ClipDistance;
};

Corner CornerOf(VertexOutput vertex)
{
    Corner corner;
    corner.texcoords[0] = vertex.texcoord0;
    corner.texcoords[1] = vertex.texcoord1;
    corner.texcoords[2] = vertex.texcoord2;
    corner.texcoords[3] = vertex.texcoord3;
    corner.texcoords[4] = vertex.texcoord4;
    corner.texcoords[5] = vertex.texcoord5;
    corner.texcoords[6] = vertex.texcoord6;
    corner.texcoords[7] = vertex.texcoord7;
    corner.texcoords[8] = vertex.texcoord8;
    corner.texcoords[9] = vertex.texcoord9;
    corner.colours[0] = vertex.colour0;
    corner.colours[1] = vertex.colour1;
    corner.normals[0] = vertex.normal0;
    corner.normals[1] = vertex.normal1;
    corner.normals[2] = vertex.normal2;
    corner.tangent = vertex.tangent0;
    corner.binormal = vertex.binormal0;
    corner.position = vertex.position;
    corner.pointCoordinates = 0.0;
    corner.clipDistance = vertex.clipDistance;
    return corner;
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

    Corner d = a;
    uint i;
    for (i = 0; i < 10; ++i)
        d.texcoords[i] = b.texcoords[i] + c.texcoords[i] - a.texcoords[i];
    for (i = 0; i < 2; ++i)
        d.colours[i] = b.colours[i] + c.colours[i] - a.colours[i];
    for (i = 0; i < 3; ++i)
        d.normals[i] = b.normals[i] + c.normals[i] - a.normals[i];
    d.tangent = b.tangent + c.tangent - a.tangent;
    d.binormal = b.binormal + c.binormal - a.binormal;
    d.position = b.position + c.position - a.position;
    d.clipDistance = b.clipDistance + c.clipDistance - a.clipDistance;
    corners.Append(a);
    corners.Append(b);
    corners.Append(c);
    corners.Append(d);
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
