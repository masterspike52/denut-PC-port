#include "basic_vertex.hlsli"

// Particles: quads that bring their own turn and centre in the eye's space, and points.

static const uint kProjectionRow = 4;

static float3 emitterCentre = c[0].xyz; // in the eye's space

struct SpriteInput
{
    float2 corner : POSITION0;
    float2 coordinates : TEXCOORD0;
    PackedDirection axisX : POSITION1; // the rows of the matrix that turns the sprite
    PackedDirection axisY : POSITION2;
    PackedDirection axisZ : POSITION3;
    float4 centre : POSITION4; // and in w 1 / the size of a texture that lies over the whole emitter
    float4 colour : COLOR0;
};

float3x3 TurnOf(SpriteInput input)
{
    return float3x3(UnpackDirection(input.axisX).xyz, UnpackDirection(input.axisY).xyz,
                    UnpackDirection(input.axisZ).xyz);
}

float3 ViewPosition(SpriteInput input)
{
    return mul(TurnOf(input), float3(input.corner, 0.0)) + input.centre.xyz;
}

VertexOutput Sprite(SpriteInput input)
{
    VertexOutput output = PlacedAt(mul(Rows4(kProjectionRow), float4(ViewPosition(input), 1.0)));
    output.texcoord0.xy = input.coordinates;
    output.colour0 = input.colour;
    return output;
}

VertexOutput Particle3d(SpriteInput input)
{
    VertexOutput output = Sprite(input);
    output.texcoord0.z = input.centre.w;
    return output;
}

// The second texture stays where the emitter is, and the sprites show their parts of it.
VertexOutput Sprite3dSpatialTexture(SpriteInput input)
{
    VertexOutput output = Sprite(input);
    const float2 fromEmitter = (ViewPosition(input).xy - emitterCentre.xy) * input.centre.w;
    output.texcoord0.zw = float2(0.5 + fromEmitter.x, 1.0 - fromEmitter.y);
    return output;
}

VertexOutput ParticleNormalMapped(SpriteInput input)
{
    VertexOutput output = Sprite(input);
    const float3x3 turn = TurnOf(input);
    output.texcoord0 = float4(input.coordinates, 0.0, 1.0);
    output.normal0 = float4(turn[0], 1.0);
    output.normal1 = float4(turn[1], 1.0);
    output.normal2 = float4(turn[2], 1.0);
    return output;
}

// ---- Points.

static float4 viewDepthRow = c[4]; // gives the depth in the eye's space, which is negative in front of it

static float3 pollenCorner = c[5].xyz; // of the box round the eye that the pollen repeats in
static float4 pollenMiddle = c[6];     // of that box, in boxes, and in w how large the points are
static float3 pollenBox = c[7].xyz;
static float2 pollenFade = c[8].xy; // a scale and an offset that fade it out at the box's far end

static float4 whirl = c[5]; // the points' least size, how much more in the middle, its height, and 1 / its reach
static float4 whirlColour = c[6];
static float4 whirlMiddleColour = c[7]; // what the middle has more

struct PointInput
{
    float4 position : POSITION0;
    uint corner : SV_VertexID;
};

struct PointOutput
{
    VertexOutput vertex;
    float pointSize : POINTSIZE;
};

PointOutput PollenPoint(PointInput input)
{
    const float3 inBox = frac(input.position.xyz - pollenMiddle.xyz);
    const float4 position = float4(inBox * pollenBox + pollenCorner, input.position.w);
    const float depth = dot(viewDepthRow, position);

    PointOutput output;
    output.vertex = PlacedAt(ToScreen(position));
    output.vertex.texcoord0 = float4(depth.xxx, saturate(depth * pollenFade.x + pollenFade.y));
    output.pointSize = pollenMiddle.w / -depth;
    PlaceCorner(input.corner, output.pointSize, output.vertex);
    return output;
}

PointOutput WhirlPoint(PointInput input)
{
    const float depth = dot(viewDepthRow, input.position);
    const float nearMiddle = 1.0 - saturate(abs(input.position.y - whirl.z) * whirl.w);

    PointOutput output;
    output.vertex = PlacedAt(ToScreen(input.position));
    output.vertex.colour0 = nearMiddle * whirlMiddleColour + whirlColour;
    output.pointSize = (nearMiddle * whirl.y + whirl.x) / -depth;
    PlaceCorner(input.corner, output.pointSize, output.vertex);
    return output;
}
