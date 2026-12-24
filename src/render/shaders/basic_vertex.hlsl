#include "basic_vertex.hlsli"

// Vertices that are only put on the screen, with their colours and texture coordinates.

static const uint kProjectionRow = 4; // where Texture25d has the projection
static const uint kViewRow = 4;       // where PositionAndViewPosition has the matrix to the eye's space

static float4 placement = c[4];      // an offset, and in w the size that packed positions from 0 to 1 stand for
static float4 wingFold = c[4];       // the sine and cosine of a butterfly's wing beat
static float3 lightDirection = c[4].xyz;
static float4 lightColour = c[5];
static float4 ambientColour = c[6];
static float4 fontScreen = c[5];     // 1 / half the font's screen's width, that half, and the same of its height
static float2 fontRow = c[6].xy;     // how far the text is moved up, and the screen's aspect
static float depthOverride = c[8].x;

struct ColourInput
{
    float4 position : POSITION0;
    float4 colour : COLOR0;
};

struct TextureInput
{
    float4 position : POSITION0;
    float2 coordinates : TEXCOORD0;
};

struct Texture3dInput
{
    float4 position : POSITION0;
    float3 coordinates : TEXCOORD0;
};

struct TextureX2Input
{
    float4 position : POSITION0;
    float2 coordinates0 : TEXCOORD0;
    float2 coordinates1 : TEXCOORD1;
};

struct TextureX3Input
{
    float4 position : POSITION0;
    float2 coordinates0 : TEXCOORD0;
    float2 coordinates1 : TEXCOORD1;
    float2 coordinates2 : TEXCOORD2;
};

struct TextureX4Input
{
    float4 position : POSITION0;
    float2 coordinates0 : TEXCOORD0;
    float2 coordinates1 : TEXCOORD1;
    float2 coordinates2 : TEXCOORD2;
    float2 coordinates3 : TEXCOORD3;
};

struct TextureColourInput
{
    float4 position : POSITION0;
    float4 colour : COLOR0;
    float2 coordinates : TEXCOORD0;
};

struct TextureX2ColourInput
{
    float4 position : POSITION0;
    float2 coordinates0 : TEXCOORD0;
    float2 coordinates1 : TEXCOORD1;
    float4 colour : COLOR0;
};

struct LitInput
{
    float4 position : POSITION0;
    float3 normal : NORMAL0;
};

struct LitTextureInput
{
    float4 position : POSITION0;
    float3 normal : NORMAL0;
    float2 coordinates : TEXCOORD0;
};

VertexOutput Position(PositionInput input)
{
    return PlacedAt(ToScreen(input.position));
}

VertexOutput PositionAndViewPosition(PositionInput input)
{
    const float4 position = float4(input.position.xyz, 1.0);
    VertexOutput output = PlacedAt(ToScreen(position));
    output.texcoord0.xyz = mul(Rows3(kViewRow), position);
    return output;
}

VertexOutput Colour(ColourInput input)
{
    VertexOutput output = PlacedAt(ToScreen(input.position));
    output.colour0 = saturate(input.colour);
    return output;
}

VertexOutput TextureTimesColour(TextureColourInput input)
{
    VertexOutput output = PlacedAt(ToScreen(input.position));
    output.colour0 = saturate(input.colour);
    output.texcoord0.xy = input.coordinates;
    return output;
}

// ---- One set of texture coordinates.

VertexOutput TexturedAt(float4 position, float2 coordinates)
{
    VertexOutput output = PlacedAt(position);
    output.texcoord0.xy = coordinates;
    return output;
}

VertexOutput Texture(TextureInput input)
{
    return TexturedAt(ToScreen(input.position), input.coordinates);
}

VertexOutput TextureNoTransform(TextureInput input)
{
    return TexturedAt(input.position, input.coordinates);
}

VertexOutput Texture3d(Texture3dInput input)
{
    VertexOutput output = PlacedAt(ToScreen(input.position));
    output.texcoord0.xyz = input.coordinates;
    return output;
}

// Billboards: the first matrix turns and moves them in the eye's space.
VertexOutput Texture25d(TextureInput input)
{
    return TexturedAt(mul(Rows4(kProjectionRow), ToScreen(input.position)), input.coordinates);
}

// The packed position has no w; its two spare bits are 0, where the Xbox gives a 1.
VertexOutput TextureWithOffset(TextureInput input)
{
    const float3 position = input.position.xyz * placement.w + placement.xyz;
    return TexturedAt(ToScreen(float4(position, 1.0)), input.coordinates);
}

VertexOutput Butterfly(TextureInput input)
{
    return TexturedAt(ToScreen(input.position * wingFold), input.coordinates);
}

VertexOutput TextureAndDepth(TextureInput input)
{
    const float4 position = ToScreen(float4(input.position.xyz, 1.0));
    VertexOutput output = TexturedAt(position, input.coordinates);
    output.texcoord0.z = position.z;
    return output;
}

VertexOutput TextureZOverride(TextureInput input)
{
    float4 position = ToScreen(input.position);
    position.z = depthOverride;
    VertexOutput output = PlacedAt(position);
    output.texcoord0 = float4(input.coordinates, 0.0, 1.0);
    return output;
}

// Text, from the pixels of the font's screen.
VertexOutput TextureNormalise(TextureInput input)
{
    float4 position = ToScreen(input.position);
    position.x = (position.x - fontScreen.y) * fontScreen.x;
    position.y = (fontScreen.w - position.y) * fontScreen.z * fontRow.y + fontRow.x;
    return TexturedAt(position, input.coordinates);
}

// ---- Several sets.

VertexOutput TextureX2(TextureX2Input input)
{
    VertexOutput output = PlacedAt(ToScreen(input.position));
    output.texcoord0.xy = input.coordinates0;
    output.texcoord1.xy = input.coordinates1;
    return output;
}

VertexOutput TextureX2ScreenSpace(TextureX2Input input)
{
    VertexOutput output = PlacedAt(input.position);
    output.texcoord0 = float4(input.coordinates0, 0.0, 1.0);
    output.texcoord1 = float4(input.coordinates1, 0.0, 1.0);
    return output;
}

VertexOutput TextureX2Colour(TextureX2ColourInput input)
{
    VertexOutput output = PlacedAt(ToScreen(input.position));
    output.texcoord0.xy = input.coordinates0;
    output.texcoord1.xy = input.coordinates1;
    output.colour0 = saturate(input.colour);
    return output;
}

VertexOutput TextureX3(TextureX3Input input)
{
    VertexOutput output = PlacedAt(ToScreen(input.position));
    output.texcoord0.xy = input.coordinates0;
    output.texcoord1.xy = input.coordinates1;
    output.texcoord2.xy = input.coordinates2;
    return output;
}

VertexOutput TextureX4(TextureX4Input input)
{
    VertexOutput output = PlacedAt(ToScreen(input.position));
    output.texcoord0.xy = input.coordinates0;
    output.texcoord1.xy = input.coordinates1;
    output.texcoord2.xy = input.coordinates2;
    output.texcoord3.xy = input.coordinates3;
    return output;
}

// ---- With one light.

// Thin things, which are lit the same from both sides.
VertexOutput PositionLit(LitInput input)
{
    VertexOutput output = PlacedAt(ToScreen(input.position));
    output.colour0 = abs(dot(input.normal, lightDirection)) * lightColour + ambientColour;
    return output;
}

VertexOutput PositionTextureLit(LitTextureInput input)
{
    VertexOutput output = TexturedAt(ToScreen(input.position), input.coordinates);
    output.colour0 = saturate(dot(input.normal, lightDirection)) * lightColour + ambientColour;
    return output;
}
