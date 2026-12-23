#include "vertex.hlsli"

// The menus' and the text's vertices. xui/render.cpp and fontcache/font_draw.cpp set the constants.

struct InterfaceOutput
{
    VertexOutput vertex;
    float3 clipDistances : SV_ClipDistance1;
};

// Of the planes in c12 to c15, those of zeros clip nothing.
void PlaceClipped(inout InterfaceOutput output, float4 position)
{
    Place(output.vertex, position);
    output.vertex.clipDistance = dot(position, c[12]);
    output.clipDistances = float3(dot(position, c[13]), dot(position, c[14]), dot(position, c[15]));
}

// c0 to c3 are the world, the view and the perspective, and c4 to c7 the way to the viewport.
float4 OnScreen(float2 place)
{
    const float3 moved = float3(dot(place, c[0].xy) + c[0].w, dot(place, c[1].xy) + c[1].w,
                                dot(place, c[3].xy) + c[3].w);
    return float4(dot(moved, c[4].xyw), dot(moved, c[5].xyw), dot(moved, c[6].xyw), dot(moved, c[7].xyw));
}

// A shape, whose texture's place comes from its own.
InterfaceOutput Shape(float2 place : POSITION0)
{
    InterfaceOutput output = (InterfaceOutput)0;
    PlaceClipped(output, OnScreen(place));
    output.vertex.texcoord0.xy = float2(dot(place, c[10].xy) + c[10].w, dot(place, c[11].xy) + c[11].w) + c[9].xy;
    return output;
}

InterfaceOutput Textured(float2 place : POSITION0, float2 texturePlace : TEXCOORD0)
{
    InterfaceOutput output = (InterfaceOutput)0;
    PlaceClipped(output, OnScreen(place));
    output.vertex.texcoord0.xy = texturePlace;
    return output;
}

struct TextVertex
{
    float2 place : POSITION0;
    float2 texturePlace : TEXCOORD0; // in texels
    float4 layer : TEXCOORD1;        // picks the texture's channel
    float4 colour : TEXCOORD2;
    float4 shadowColour : TEXCOORD3;
    float2 shadows : TEXCOORD4;
};

InterfaceOutput Text(TextVertex input)
{
    static const float2 toClip = c[0].xy;    // two over the target's size
    static const float2 texelSize = c[5].xy;

    InterfaceOutput output = (InterfaceOutput)0;
    const float2 pixel = input.place.x * c[1].xy + input.place.y * c[2].xy + c[4].xy - 0.5;
    PlaceClipped(output, float4(pixel.x * toClip.x - 1.0, 1.0 - pixel.y * toClip.y, 0.0, 1.0));
    output.vertex.texcoord0.xy = input.texturePlace * texelSize;
    output.vertex.texcoord1 = input.layer;
    output.vertex.texcoord2 = input.colour;
    output.vertex.texcoord3 = input.shadowColour;
    output.vertex.texcoord4.xy = input.shadows;
    return output;
}
