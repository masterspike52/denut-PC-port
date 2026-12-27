#include "effects_vertex.hlsli"
#include "memory.hlsli"
#include "wind_quaternion.hlsli"

// Moves what the wind carries by one step, and writes it where the next step and the drawing read it.

static const uint kElements = 5;             // that are written for each
static const float kGreatestDistance = 150.0; // from the eye

static float4 placeStream = c[192];
static float4 motionStream = c[193];
static float timeStep = c[194].x;
static float windStrength = c[194].y;
static float damping = c[194].z;
static float inverseCount = c[194].w;
static float3 volumeCorner = c[195].xyz;
static float3 volumeScale = c[196].xyz;
static float3 eye = c[197].xyz;

Texture3D<float4> wind : register(t0);
SamplerState windSampler_linear_volumelinear : register(s0);
Texture1D<float4> noise : register(t1);
SamplerState noiseSampler_linear : register(s1);
RWByteAddressBuffer memory192 : register(u4); // both streams are in it

struct SpriteInput
{
    float3 position : POSITION0;
    float4 turn : TEXCOORD0;
    float4 velocity : TEXCOORD1;
    float4 spin : TEXCOORD2; // the axis and how fast
    uint id : SV_VertexID;
};

// The volume has y and z the other way round.
float3 WindAt(float3 position)
{
    const float3 place = (position - volumeCorner) * volumeScale;
    const float3 value = Arranged(wind.SampleLevel(windSampler_linear_volumelinear, place.xzy, 0.0), 0).xzy;
    return (value * 2.0 - 1.0) * windStrength;
}

// Its length stays 1, as the halves it's kept in would otherwise change the size of what turns a little each step.
float4 Turned(float4 turn, float4 spin)
{
    float s, co;
    sincos(0.5 * timeStep * spin.w, s, co);
    return normalize(Product(turn, float4(spin.xyz * s, co)));
}

VertexOutput WindMemExport(SpriteInput input)
{
    const uint number = input.id + baseVertex;
    float3 position = input.position;
    float3 velocity = input.velocity.xyz;

    // What's too far behind goes to the other side of the eye, at one of many distances.
    const float3 toEye = eye - position;
    if (dot(toEye, toEye) > kGreatestDistance * kGreatestDistance)
    {
        const float place = float(number) * inverseCount;
        position += toEye * (Arranged(noise.SampleLevel(noiseSampler_linear, place, 0.0), 1).x + 0.5);
        velocity *= -0.5;
    }

    const float3 air = WindAt(position);
    const float3 force = air * length(air);
    position += velocity * timeStep + force * timeStep * timeStep;
    if (dot(velocity, velocity) > 1.0)
        velocity *= damping;
    velocity += force * timeStep;

    const uint first = number * kElements;
    Export(memory192, placeStream, first, float4(position.xy, 0.0, 0.0));
    Export(memory192, placeStream, first + 1, float4(position.z, 1.0, 0.0, 0.0));
    Export(memory192, motionStream, first + 2, Turned(input.turn, input.spin));
    Export(memory192, motionStream, first + 3, float4(velocity, input.velocity.w));
    Export(memory192, motionStream, first + 4, input.spin);

    VertexOutput output = (VertexOutput)0;
    Place(output, float4(5.0, 1.0, 0.0, 2.0)); // off the screen
    return output;
}
