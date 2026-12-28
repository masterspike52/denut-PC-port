#include "memory.hlsli"
#include "vertex.hlsli"

// Foam: points that fall onto the simulated water and then float along with it. Each frame writes them for the next.

static const float kDrag = 0.99;
static const float kGravity = 0.015;
static const float kFloatingAge = 0.005; // how much life a frame on the water takes
static const float kLeastSpeed = 0.01;
static const float kFarthest = 250.0;
static const float kHidden = -10000.0;

static float4 viewPlane = c[35];
static float4 worldToMap = c[36]; // a scale and an offset for x, then for z
static float4 newPlaceRange = c[39]; // a scale and an offset for the place on the screen, then for the life
static float2 randomOffset = c[40].xy;
static float4 depthToView = c[44]; // the view's size at a distance of 1, then what makes a depth a distance
static float cellSize = c[46].z;
static float2 heightToWorld = c[52].xy;

Texture2D<float4> sceneDepth : register(t16);
Texture2D<float4> velocities : register(t17);
Texture2D<float4> randomNumbers : register(t18);
Texture2D<float4> heights : register(t19);
SamplerState depthSampler_t16 : register(s0);
SamplerState velocitySampler_t17 : register(s1);
SamplerState randomSampler_t18 : register(s2);
SamplerState heightSampler_t19 : register(s3);

RWByteAddressBuffer memory38 : register(u4);

struct FoamInput
{
    float4 position : POSITION0; // and how much of its life is left
    float3 velocity : COLOR0;
};

struct FoamOutput
{
    VertexOutput vertex;
    float cullDistance : CULL_DISTANCE;
};

// Somewhere on the ground that can be seen.
float4 NewFoam(float2 oldPlace, float number)
{
    const float2 at = frac(oldPlace + randomOffset + number * float2(1.1, 1.2));
    const float4 random = Arranged(randomNumbers.SampleLevel(randomSampler_t18, at, 0.0), 18);
    const float2 screen = random.xy * newPlaceRange.x + newPlaceRange.y;
    const float2 place = screen * float2(0.5, -0.5) + 0.5;
    const float depth = Arranged(sceneDepth.SampleLevel(depthSampler_t16, place, 0.0), 16).x;
    const float away = depthToView.w / (depth + depthToView.z);
    const float4 inView = float4(screen * away * depthToView.xy, away, 1.0);
    return float4(dot(inView, c[48]), kHidden, dot(inView, c[50]), random.w * newPlaceRange.z + newPlaceRange.w);
}

// How the water carries what floats on it: along its velocity, down its slopes and up with the speed.
float3 Carried(float2 flow, float2 slopes, float speed)
{
    const float2 along = -0.5 * flow / sqrt(slopes * slopes + cellSize * cellSize);
    const float up = dot(along, slopes) * 0.25 + speed * 0.5;
    return float3(along.x * cellSize, max(up, 0.0), along.y * cellSize);
}

FoamOutput MoveFoam(FoamInput input, uint id : SV_VertexID)
{
    const uint number = id + baseVertex;
    float3 position = input.position.xyz;
    const float2 place = saturate(position.xz * worldToMap.xz + worldToMap.yw);
    const float height = Arranged(heights.SampleLevel(heightSampler_t19, place, 0.0), 19).x * heightToWorld.x +
                         heightToWorld.y;
    const float2 next = float2(Arranged(heights.SampleLevel(heightSampler_t19, place, 0.0, int2(1, 0)), 19).x,
                               Arranged(heights.SampleLevel(heightSampler_t19, place, 0.0, int2(0, 1)), 19).x) *
                            heightToWorld.x + heightToWorld.y;
    const float2 flow = Arranged(velocities.SampleLevel(velocitySampler_t17, place, 0.0), 17).xy;

    const float falling = saturate((position.y - height) * 100.0);
    const float floating = 1.0 - falling;
    float3 velocity = input.velocity;
    velocity.y -= falling * kGravity;
    velocity *= kDrag;
    position += velocity;

    const float3 carried = Carried(flow, next - height, length(velocity.xz));
    position = lerp(position, float3(position.x + carried.x, height + carried.y, position.z + carried.z), floating);
    velocity = lerp(velocity, carried, floating);
    const float speed = length(velocity);
    const float life = saturate(input.position.w - floating * kFloatingAge);

    float4 newPosition = float4(position, life);
    float4 newVelocity = float4(velocity, speed);
    const bool isFar = dot(viewPlane, float4(position, 1.0)) >= kFarthest;
    if (life == 0.0 || speed < kLeastSpeed || isFar)
    {
        newPosition = NewFoam(position.xy, float(number));
        newVelocity = 0.0;
    }
    Export(memory38, c[38], number * 2, newPosition);
    Export(memory38, c[38], number * 2 + 1, newVelocity);

    FoamOutput output = (FoamOutput)0;
    Place(output.vertex, newPosition);
    output.vertex.texcoord0.xyz = place.xyy;
    output.cullDistance = kCulled; // nothing is drawn
    return output;
}
