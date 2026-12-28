#ifndef DENUT_VERTEX_HLSLI
#define DENUT_VERTEX_HLSLI

// What every vertex shader of the game gets. The numbers of the constants are the game's registers.
cbuffer FloatConstants : register(b0)
{
    float4 c[256];
};

// render::VertexDrawConstants
cbuffer DrawConstants : register(b1)
{
    uint4 boolConstants[2];
    uint4 stacks[8];            // by the fetch constant: how a stack of pictures is read
    float4 positionTransform;   // from the Xbox's pixel centres to Direct3D 11's: a scale, and an offset times w
    float4 depthTransform;      // the same for the depth, in x and y
    float4 clipPlane;           // zeros when there's none
    int baseVertex;             // which SV_VertexID doesn't include
    float2 pixelScale;          // 2 / the viewport's size
    float greatestPointSize;
    uint4 vertexElements[16];   // of the buffer element_<usage> in t(96 + i): where the first vertex's is, the stride
    float4 drawMotion[4];
};

// The same draws make several pictures, which only differ in this: 1 for how things were a frame ago, 0 for now.
cbuffer PictureConstants : register(b4)
{
    float pictureLeft;
};

// What a place in clip space changes by back to where it was a frame ago, as the rows to multiply it with.
static float4x4 motion = float4x4(drawMotion[0], drawMotion[1], drawMotion[2], drawMotion[3]);

#include "components.hlsli"

// Without what a shader doesn't have, these are zeros. Pixel shaders get them in the same order.
struct VertexOutput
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
    precise float4 position : SV_Position;
    float clipDistance : SV_ClipDistance;
};

// Vertex shaders' bool constants, 0 to 127.
bool Switch(uint number)
{
    return (boolConstants[0][number / 32] >> (number % 32) & 1) != 0;
}

// Where a place in clip space is in the picture that's being drawn. What's without perspective is laid over the screen.
precise float4 ToPicture(precise float4 position)
{
    precise const float4 back = mul(position, motion) * pictureLeft;
    precise const float4 moved = position + back;
    return position.w == 1.0 ? position : moved;
}

// Sets the position from the game's, whose clip space has other pixel centres.
void Place(inout VertexOutput output, precise float4 position)
{
    output.clipDistance = dot(position, clipPlane);
    position = ToPicture(position);
    output.position = float4(position.xy * positionTransform.xy + position.w * positionTransform.zw,
                             position.z * depthTransform.x + position.w * depthTransform.y, position.w);
}

// Triangles are left out when all their corners have kCulled for this. Metal has nothing like it, but it can cut them at a
// plane that only takes a sliver off those that stay.
#ifdef METAL
#define CULL_DISTANCE SV_ClipDistance1
static const float kCulled = -0.000001;
#else
#define CULL_DISTANCE SV_CullDistance
static const float kCulled = -1.0;
#endif

// A point with a size is a square around its place, and PointPlace is where in it a pixel is. The shader runs for each of
// its four corners, whose number is SV_VertexID, and gives a POINTSIZE for the renderer to know that.
void PlaceCorner(uint corner, float size, inout VertexOutput vertex)
{
    const float2 place = float2(corner & 1, corner >> 1);
    vertex.position.xy += (place - 0.5) * float2(1.0, -1.0) * pixelScale * clamp(size, 1.0, greatestPointSize) *
                          vertex.position.w;
    vertex.binormal0.xy = place;
}

// The three or four constants from one on as the rows of a matrix.
float3x4 Rows3(uint first)
{
    return float3x4(c[first], c[first + 1], c[first + 2]);
}

float4x4 Rows4(uint first)
{
    return float4x4(c[first], c[first + 1], c[first + 2], c[first + 3]);
}

// ---- Vertices read from memory, in the formats that the game has.

// Where the vertex with that number has the element in t(96 + place).
uint ElementAt(uint place, uint number)
{
    return vertexElements[place].x + number * vertexElements[place].y;
}

float2 ReadHalf2(ByteAddressBuffer from, uint at)
{
    const uint packed = from.Load(at);
    return f16tof32(uint2(packed & 0xFFFF, packed >> 16));
}

float4 ReadHalf4(ByteAddressBuffer from, uint at)
{
    const uint2 packed = from.Load2(at);
    return f16tof32(uint4(packed.x & 0xFFFF, packed.x >> 16, packed.y & 0xFFFF, packed.y >> 16));
}

int4 ReadShort4(ByteAddressBuffer from, uint at)
{
    const int2 packed = asint(from.Load2(at));
    return int4(packed.x << 16 >> 16, packed.x >> 16, packed.y << 16 >> 16, packed.y >> 16);
}

// Four bytes from 0 to 1.
float4 ReadUnits4(ByteAddressBuffer from, uint at)
{
    return float4(from.Load(at) >> uint4(0, 8, 16, 24) & 0xFF) / 255.0;
}

float4 UnpackDirection(uint4 packed)
{
    const int4 value = int4(packed << uint4(22, 22, 22, 30)) >> int4(22, 22, 22, 30);
    return max(float4(value) / float4(511.0, 511.0, 511.0, 1.0), -1.0);
}

// One of those in a vertex. Metal can't give them as whole numbers, only as what they are of the greatest.
#ifdef METAL
typedef float4 PackedDirection;

float4 UnpackDirection(float4 shares)
{
    return UnpackDirection(uint4(round(shares * float4(1023.0, 1023.0, 1023.0, 3.0))));
}
#else
typedef uint4 PackedDirection;
#endif

// Three components of ten bits from -1 to 1, and a sign.
float4 ReadDirection(ByteAddressBuffer from, uint at)
{
    return UnpackDirection(from.Load(at) >> uint4(0, 10, 20, 30) & uint4(0x3FF, 0x3FF, 0x3FF, 3));
}

#endif
