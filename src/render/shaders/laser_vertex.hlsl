#include "effects_vertex.hlsli"

// A laser's beam and muzzle flash, which turn to the eye, and the tube and caps in which its light is drawn.

static const uint kBeamRow = 192; // from the beam's own space, where it goes along z, to the world
static const uint kViewProjectionRow = 196;
static const uint kViewRow = 200;
static const uint kProjectionRow = 203;

static float beamLength = c[195].x;
static float beamRadius = c[195].y;
static float pulsePhase = c[207].x;

struct BeamInput
{
    float4 position : POSITION0; // w is the side, -1 or 1
};

VertexOutput GlowAt(float3 position)
{
    const float4 clip = Projected(kViewProjectionRow, Moved(kBeamRow, position));

    VertexOutput output = (VertexOutput)0;
    Place(output, clip);
    const float4 shown = ToPicture(clip);
    output.texcoord0.xy = ScreenCoordinates(shown) * shown.w;
    output.texcoord1 = shown;
    return output;
}

VertexOutput LaserGlow(PositionInput input)
{
    return GlowAt(float3(input.position.xy, input.position.z * beamLength));
}

VertexOutput LaserGlowCap(PositionInput input)
{
    return GlowAt(input.position);
}

// Moves the vertex across the beam as the eye sees it, by a radius that pulses.
float4 BesideBeam(float3 position, float side)
{
    const float3x4 beam = Rows3(kBeamRow);
    const float3 axis = mul((float3x3)Rows3(kViewRow), float3(beam[0].z, beam[1].z, beam[2].z));
    const float3 start = Moved(kViewRow, float3(beam[0].w, beam[1].w, beam[2].w));
    const float3 across = normalize(cross(axis, -start));

    const float radius = beamRadius * (1.0 + 0.5 * Wave(pulsePhase));
    const float3 inView = Moved(kViewRow, Moved(kBeamRow, position));
    return Projected(kProjectionRow, inView + across * side * radius);
}

VertexOutput LaserBeam(BeamInput input)
{
    const float3 position = input.position.xyz;
    const float side = input.position.w;

    VertexOutput output = (VertexOutput)0;
    Place(output, BesideBeam(float3(position.xy, position.z * beamLength), side));
    output.texcoord0.xy = float2(position.z, side * 0.5 + 0.5);
    return output;
}

// The flash has its texture's coordinates where the beam has x and y.
VertexOutput LaserBeamMuzzle(BeamInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, BesideBeam(float3(0.0, 0.0, input.position.z), input.position.w));
    output.texcoord0.xy = input.position.xy;
    return output;
}
