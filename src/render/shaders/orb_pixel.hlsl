#include "effects_pixel.hlsli"

// Balls that bend the scene behind them: orbs, energy shields and electromagnetic pulses. Each side is a draw.

static const float3 kToLight = float3(0.6324555, -0.6324555, 0.4472136);

static float4 projectionTerms = c[192];
static float radius = c[193].x;
static float centreDepth = c[193].y;
static float2 sparksPlace = c[193].zw; // a random one
static float4 orbColour = c[194];
static float pulseAlpha = c[194].x;

Texture2D<float4> scene : register(t0);
SamplerState sceneSampler_linear : register(s0);
Texture2D<float4> sparks : register(t1);
SamplerState sparksSampler_linear : register(s1);

struct BallOutput
{
    float4 colour : SV_Target0;
    float depth : SV_Depth;
};

struct Ball
{
    float3 normal; // to the eye
    float3 behind; // the scene there
    float depth;
};

// The side is 1 for the front and -1 for the back.
Ball BallAt(PixelInput input, float side)
{
    const float2 place = input.texcoord0.xy;
    const float left = 1.0 - dot(place, place);
    if (left <= 0.0)
        discard;

    Ball ball;
    ball.normal = float3(place, sqrt(max(left, 0.0)));
    const float2 bend = left > 0.0 ? side * 0.4 * (1.0 - ball.normal.z) * Normalized(place) : 0.0;
    ball.behind = TexelAt(scene, sceneSampler_linear, 0, input.texcoord0.zw + bend).xyz;
    ball.depth = DepthOf(centreDepth + side * ball.normal.z * radius, projectionTerms);
    return ball;
}

float Highlight(float3 normal)
{
    return pow(saturate(dot(normalize(normal), kToLight)), 8.0);
}

float3 SparksAt(float2 place)
{
    const float4 value = Arranged(sparks.Sample(sparksSampler_linear, (place * 0.5 + 0.5) * 0.4 + sparksPlace), 1);
    return value.xyz * value.w;
}

BallOutput Orb(PixelInput input)
{
    const Ball ball = BallAt(input, 1.0);
    BallOutput output;
    output.colour = Tested(float4(ball.behind * orbColour.xyz + Highlight(ball.normal), orbColour.w));
    output.depth = ball.depth;
    return output;
}

BallOutput OrbBack(PixelInput input)
{
    const Ball ball = BallAt(input, -1.0);
    BallOutput output;
    output.colour = Tested(float4(ball.behind * orbColour.xyz, orbColour.w));
    output.depth = ball.depth;
    return output;
}

BallOutput Emp(PixelInput input)
{
    const Ball ball = BallAt(input, 1.0);
    const float3 colour = ball.behind + SparksAt(input.texcoord0.xy) + Highlight(ball.normal);
    BallOutput output;
    output.colour = Tested(float4(colour, pulseAlpha));
    output.depth = ball.depth;
    return output;
}

BallOutput EmpBack(PixelInput input)
{
    const Ball ball = BallAt(input, -1.0);
    BallOutput output;
    output.colour = Tested(float4(ball.behind + SparksAt(input.texcoord0.xy), pulseAlpha));
    output.depth = ball.depth;
    return output;
}
