#include "vertex.hlsli"
#include "memory.hlsli"

// Sails and other cloth of the models: grids of points with springs between them, moved once a step.

static const uint kSeveralSwitch = 0; // several membranes are in the buffers, one after the other
static const uint kMostFurther = 8;   // of them after the first one
static const uint kFirstPointsRow = 192;
static const uint kGridRow = 194;
static const uint kSpringRow = 207; // two constants for each membrane
static const uint kFrameRow = 204;  // in the drawing's shader, with three
static const uint kWindRow = 225;
static const uint kWinds = 2;

static float4 newPointStream = c[203];
static float4 velocityStream = c[204];
static float3 steadyForce = c[205].xyz;
static float timeStep = c[205].w;
static float3 noiseTerms = c[206].xyz; // how much of its fraction is taken, the range and the least

ByteAddressBuffer element_POSITION0_float4 : register(t96);
ByteAddressBuffer element_POSITION1_float4 : register(t96);
Texture2D<float4> noise : register(t0);
SamplerState noiseSampler_point : register(s0);
RWByteAddressBuffer memory203 : register(u4);
RWByteAddressBuffer memory204 : register(u5);

struct SimulationInput
{
    float4 position : POSITION0; // a point whose w is above zero is fixed
    float3 velocity : POSITION1;
    uint id : SV_VertexID;
};

struct ReconstructionInput
{
    float3 restPosition : POSITION0;
    float3 position : POSITION1;
    uint id : SV_VertexID;
};

struct GridPlace
{
    uint membrane;
    float columns;
    float column;
    float row;
    float2 further; // above zero when there's another column, and another row
};

GridPlace GridPlaceOf(float number)
{
    uint membrane = 0;
    float inMembrane = number;
    if (Switch(kSeveralSwitch))
    {
        [unroll]
        for (uint i = 0; i < kMostFurther; ++i)
        {
            const float first = c[kFirstPointsRow + i / 4][i % 4];
            if (number < first)
                break;
            membrane = i + 1;
            inMembrane = number - first;
        }
    }

    // The columns, 1 / them, and the last column's and row's numbers less 0.1.
    const float4 grid = c[kGridRow + membrane];
    const float rows = inMembrane * grid.y;
    GridPlace place;
    place.membrane = membrane;
    place.columns = grid.x;
    place.column = grid.x * frac(rows);
    place.row = floor(rows);
    place.further = grid.zw - float2(place.column, place.row);
    return place;
}

// ---- The simulation.

struct Forces
{
    float3 sum;
    float stretch; // of all springs together, as shares
};

float3 NoiseOf(float number)
{
    const float rows = number / 127.0;
    float2 size;
    noise.GetDimensions(size.x, size.y);
    const float2 place = float2(frac(rows), floor(rows) / 127.0) + 0.5 / size;
    const float3 value = Arranged(noise.SampleLevel(noiseSampler_point, place, 0.0), 0).xyz;
    return frac(value * noiseTerms.x) * noiseTerms.y + noiseTerms.z;
}

// A spring pulls much more when it's too long than it pushes when it's too short.
void AddSpring(inout Forces forces, float3 position, uint neighbour, float restLength, float inverseRoom,
               float4 springs)
{
    const float3 offset = asfloat(element_POSITION0_float4.Load3(ElementAt(0, neighbour))) - position;
    const float distance = length(offset);
    if (distance <= 0.01)
        return;

    const float stretch = (distance - restLength) * inverseRoom;
    const float strength = abs(stretch) * sqrt(abs(stretch)) * (stretch > 0.0 ? 1.0 : -0.01);
    forces.stretch += stretch;
    forces.sum += offset / distance * clamp(strength * springs.z, -springs.w, springs.w);
}

VertexOutput MembranesSimulation(SimulationInput input)
{
    const uint number = input.id + baseVertex;
    const GridPlace place = GridPlaceOf(number);
    const uint columns = uint(place.columns);
    const float3 position = input.position.xyz;

    // The lengths at rest along the rows and columns and 1 / the rooms to stretch, then the damping, the top speed, the
    // springs' strength and their greatest pull.
    const float4 rest = c[kSpringRow + place.membrane * 2];
    const float4 springs = c[kSpringRow + place.membrane * 2 + 1];

    Forces forces;
    forces.sum = steadyForce + NoiseOf(number);
    forces.stretch = 0.0;
    if (place.column > 0.0)
        AddSpring(forces, position, number - 1, rest.x, rest.z, springs);
    if (place.further.x > 0.0)
        AddSpring(forces, position, number + 1, rest.x, rest.z, springs);
    if (place.row > 0.0)
        AddSpring(forces, position, number - columns, rest.y, rest.w, springs);
    if (place.further.y > 0.0)
        AddSpring(forces, position, number + columns, rest.y, rest.w, springs);

    // Each wind is a ball, with its radius squared in w, and then what it adds to the velocity in there.
    float3 velocity = input.velocity;
    [unroll]
    for (uint i = 0; i < kWinds; ++i)
    {
        const float4 ball = c[kWindRow + i * 2];
        const float3 fromCentre = position - ball.xyz;
        if (forces.stretch < 6.0 && dot(fromCentre, fromCentre) < ball.w)
            velocity += c[kWindRow + i * 2 + 1].xyz;
    }

    float3 move = velocity * timeStep + 0.5 * forces.sum * timeStep * timeStep;
    const float moved = length(move);
    if (moved > 4.0)
        move *= 4.0 / moved;

    velocity += forces.sum * timeStep;
    velocity *= pow(abs(springs.x), 30.0 * timeStep * max(0.25 * forces.stretch, 1.0));
    const float speed = length(velocity);
    if (speed > springs.y)
        velocity *= springs.y / speed;

    const bool isFixed = input.position.w > 0.0;
    Export(memory203, newPointStream, number, float4(isFixed ? position : position + move, input.position.w));
    Export(memory204, velocityStream, number, float4(isFixed ? 0.0 : velocity, 0.0));

    VertexOutput output = (VertexOutput)0;
    Place(output, float4(1.5, 0.5, 1.0, 0.01)); // off the screen
    return output;
}

// ---- The matrices that a membrane's model is drawn with, one for each point.

static const uint kMatrixElements = 4; // of which the fourth isn't written

float3 PointAt(uint number)
{
    return asfloat(element_POSITION1_float4.Load3(ElementAt(0, number)));
}

VertexOutput MembranesMatrixReconstruction(ReconstructionInput input)
{
    const uint number = input.id + baseVertex;
    const GridPlace place = GridPlaceOf(number);
    const uint columns = uint(place.columns);
    const float3 position = input.position;

    // At the last column and row the neighbours on the other side have to do.
    const float3 across = place.further.x > 0.0 ? PointAt(number + 1) - position : position - PointAt(number - 1);
    const float3 up =
        place.further.y > 0.0 ? position - PointAt(number + columns) : PointAt(number - columns) - position;
    const float3 normal = cross(up, across);
    const float3x3 frame = float3x3(normalize(across), normalize(normal), normalize(cross(across, normal)));
    const uint restRow = kFrameRow + place.membrane * 3;
    const float3x3 restFrame = float3x3(c[restRow].xyz, c[restRow + 1].xyz, c[restRow + 2].xyz);

    const float3x3 turn = mul(transpose(frame), restFrame);
    const float3 shift = 0.01 * (position - mul(turn, input.restPosition));
    [unroll]
    for (uint i = 0; i < 3; ++i)
        Export(memory203, newPointStream, number * kMatrixElements + i, float4(turn[i], shift[i]));

    VertexOutput output = (VertexOutput)0;
    Place(output, float4(3.0, 0.0, 1.0, 0.01)); // off the screen
    return output;
}
