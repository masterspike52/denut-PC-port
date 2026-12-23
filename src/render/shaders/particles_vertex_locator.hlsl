#include "particles_motion.hlsli"
#include "memory.hlsli"

// Tell the game where each particle is and which way it goes, with ParticleSystem_vf3_helper_8231F898's constants.

RWByteAddressBuffer memory194 : register(u4); // two float4 a particle

static float time = c[192].w;
static float halfGravity = c[193].x;
static float2 drag = c[193].yz;
static float gravity = c[193].w;
static float4 locators = c[194];
static float4 wobbleReach = c[195];
static float4 wobbleRates = c[196];

struct AcceleratedInput
{
    float3 position : POSITION0;
    float3 velocity : TEXCOORD0;
    float3 acceleration : TEXCOORD1;
    float2 birthAndDeath : TEXCOORD2;
};

struct ThetaInput
{
    float3 position : POSITION0;
    float4 velocityAndLife : TEXCOORD1;
    float birth : TEXCOORD3;
};

struct ColouredInput
{
    float3 position : POSITION0;
    float4 velocityAndLife : TEXCOORD1;
    float birth : TEXCOORD2;
};

struct RingInput
{
    float3 position : POSITION0;
    float4 velocityAndLife : TEXCOORD1;
    float birth : TEXCOORD2;
    int packedAxis : NORMAL0; // 10, 11 and 11 bits
    float2 axisMotion : TEXCOORD3;
};

// A dead particle's locator is all zeros. Nothing is drawn.
VertexOutput Tell(uint id, bool isDead, float3 position, float3 velocity)
{
    const uint element = (id + baseVertex) * 2;
    Export(memory194, locators, element, isDead ? 0.0 : float4(position, 1.0));
    Export(memory194, locators, element + 1, isDead ? 0.0 : float4(Normalized(velocity), 0.0));
    return (VertexOutput)0;
}

float3 Fallen(float3 position, float3 velocity, float age)
{
    return position + Dragged(velocity, age, drag) - float3(0.0, halfGravity * age * age, 0.0);
}

VertexOutput LocatorBasic(AcceleratedInput input, uint id : SV_VertexID)
{
    const float age = time - input.birthAndDeath.x;
    const float3 position = input.position + input.velocity * age + input.acceleration * 0.5 * age * age;
    return Tell(id, time >= input.birthAndDeath.y, position, input.velocity + input.acceleration * age);
}

VertexOutput LocatorTheta(ThetaInput input, uint id : SV_VertexID)
{
    const float3 velocity = input.velocityAndLife.xyz;
    const float age = time - input.birth;
    return Tell(id, time >= input.birth + input.velocityAndLife.w, Fallen(input.position, velocity, age),
                velocity - float3(0.0, gravity * age, 0.0));
}

VertexOutput LocatorThetaColoured(ColouredInput input, uint id : SV_VertexID)
{
    const float3 velocity = input.velocityAndLife.xyz;
    const float life = input.velocityAndLife.w;
    const float age = time - input.birth;
    const float3 position = Fallen(input.position, velocity, age) +
                            Wobble(input.birth, age, age / life, wobbleReach, wobbleRates);
    return Tell(id, time >= input.birth + life, position, velocity - float3(0.0, gravity * age, 0.0));
}

VertexOutput LocatorThetaRing(RingInput input, uint id : SV_VertexID)
{
    const RingMotion ring = ReadRing(input.packedAxis, input.axisMotion);
    const float age = time - input.birth;
    float3 velocity = input.velocityAndLife.xyz;
    // The game leaves the age out of the ring's part.
    const float3 direction = velocity + ring.axis * (ring.speed + 2.0 * ring.halfAcceleration) -
                             float3(0.0, gravity * age, 0.0);
    const float3 shift = MoveAlongRing(ring, age, Switch(0), velocity);
    return Tell(id, time >= input.birth + input.velocityAndLife.w, Fallen(input.position, velocity, age) + shift,
                direction);
}
