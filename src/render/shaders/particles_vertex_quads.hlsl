#include "particles_motion.hlsli"

// Particles that are quads turned in space by a quaternion: explosions' pieces and QuadParticleSystem's.

static const uint kScreenRow = 192;

// The quads of an asset, from QuadParticleSystem_vf7_helper.
static float fallAcceleration = c[196].x;
static float time = c[196].y;
static float2 drag = c[196].zw;
static float4 facingTurn = c[197]; // about the height, towards the camera
static float fadeInEnd = c[198].x;
static float fadeInScale = c[198].y;
static float middleScale = c[198].z;
static float fadeOutScale = c[198].w;

struct TurnedInput
{
    float3 position : POSITION0;
    float4 cornerAndCoordinates : TEXCOORD0;
    float4 colour : COLOR0;
    float4 turn : TEXCOORD1;
};

struct IndependentInput
{
    float3 position : POSITION0;
    float4 velocityAndGravity : TEXCOORD0;
    float4 cornerAndCoordinates : TEXCOORD1;
    float4 colour : COLOR0;
    float2 birthAndLife : TEXCOORD2;
    float4 turn : TEXCOORD3;
    float4 spin : TEXCOORD4; // its axis, and radians a second
};

struct AssetInput
{
    float4 positionAndBirth : POSITION0;
    float3 colour : COLOR0;
    float4 corners : TEXCOORD0; // at its birth and its death
    float4 coordinatesAndAlphas : TEXCOORD4; // the second alpha is what it has more than the first
    float4 velocityAndLife : TEXCOORD1;
    float4 turn : TEXCOORD2;
    float4 spin : TEXCOORD3;
};

struct FlyingInput
{
    float4 positionAndBirth : POSITION0;
    float3 colour : COLOR0;
    float4 corners : TEXCOORD0;
    float4 coordinatesAndAlphas : TEXCOORD4;
    float4 velocityAndLife : TEXCOORD1;
};

// The turn that does the second and then the first.
float4 Combine(float4 first, float4 second)
{
    return float4(first.w * second.xyz + second.w * first.xyz + cross(first.xyz, second.xyz),
                  first.w * second.w - dot(first.xyz, second.xyz));
}

float3 Turned(float3 v, float4 turn)
{
    return v * (turn.w * turn.w - dot(turn.xyz, turn.xyz)) +
           2.0 * (turn.xyz * dot(turn.xyz, v) + turn.w * cross(turn.xyz, v));
}

float4 Spun(float4 spin, float age)
{
    float sine, cosine;
    sincos((frac(spin.w * age / kTwoPi + 0.5) - 0.5) * kTwoPi * 0.5, sine, cosine);
    return float4(spin.xyz * sine, cosine);
}

// The turn from one of the axes to a direction, about what is upright to both and as far as their cosine says.
float4 TurnTo(float3 upright, float cosine)
{
    float halfSine, halfCosine;
    sincos(RoughAcos(cosine) * 0.5, halfSine, halfCosine);
    return float4(upright * halfSine, halfCosine);
}

// Those that can't be seen all go to one place behind the near plane.
void PlaceQuad(inout VertexOutput output, float3 position, float2 corner, float4 turn, bool isVisible)
{
    if (!isVisible)
    {
        Place(output, float4(0.0, 0.0, -1.0, 1.0));
        return;
    }
    const float3 world = position + Turned(float3(corner, 0.0), turn);
    Place(output, mul(Rows4(kScreenRow), float4(world, 1.0)));
    output.normal0.xyz = Turned(float3(0.0, 0.0, 1.0), turn);
    output.binormal0.xyz = Turned(float3(0.0, 1.0, 0.0), turn);
}

VertexOutput QuadTurned(TurnedInput input)
{
    VertexOutput output = (VertexOutput)0;
    output.texcoord0.xy = input.cornerAndCoordinates.zw;
    output.colour0 = input.colour;
    PlaceQuad(output, input.position, input.cornerAndCoordinates.xy, input.turn, input.colour.w > 0.0);
    return output;
}

VertexOutput QuadIndependent(IndependentInput input)
{
    const float age = time - input.birthAndLife.x;
    const float left = input.birthAndLife.y - age;
    float3 position = input.position + input.velocityAndGravity.xyz * age;
    position.y += 0.5 * input.velocityAndGravity.w * age * age;

    VertexOutput output = (VertexOutput)0;
    output.texcoord0.xy = input.cornerAndCoordinates.zw;
    output.colour0 = input.colour;
    PlaceQuad(output, position, input.cornerAndCoordinates.xy, Combine(input.turn, Spun(input.spin, age)),
              input.colour.w * left > 0.0);
    return output;
}

float AssetAlpha(float used, float2 alphas)
{
    const float2 steps = float2(used * fadeInScale, (used - fadeInEnd) * middleScale);
    const float2 parts = saturate(saturate(steps) * alphas);
    return saturate(parts.x + parts.y) * saturate((1.0 - used) * fadeOutScale);
}

VertexOutput FinishAsset(FlyingInput input, float age, float4 turn)
{
    const float used = age / input.velocityAndLife.w;
    const float alpha = AssetAlpha(used, input.coordinatesAndAlphas.zw);
    float3 position = input.positionAndBirth.xyz + Dragged(input.velocityAndLife.xyz, age, drag);
    position.y += 0.5 * fallAcceleration * age * age;

    VertexOutput output = (VertexOutput)0;
    output.colour0 = float4(input.colour, alpha);
    output.normal0.w = input.coordinatesAndAlphas.x;
    output.binormal0.w = input.coordinatesAndAlphas.y;
    PlaceQuad(output, position, lerp(input.corners.xy, input.corners.zw, used), turn, alpha > 0.0);
    return output;
}

VertexOutput AssetQuad(AssetInput input)
{
    FlyingInput quad;
    quad.positionAndBirth = input.positionAndBirth;
    quad.colour = input.colour;
    quad.corners = input.corners;
    quad.coordinatesAndAlphas = input.coordinatesAndAlphas;
    quad.velocityAndLife = input.velocityAndLife;
    const float age = time - input.positionAndBirth.w;
    return FinishAsset(quad, age, Combine(input.turn, Spun(input.spin, age)));
}

float3 FlightDirection(FlyingInput input, float age)
{
    float3 velocity = input.velocityAndLife.xyz * exp2(drag.y * age);
    velocity.y += fallAcceleration * age;
    return Normalized(velocity);
}

// Its height points where it flies, and it faces the camera as far as that lets it.
VertexOutput AssetQuadUpAlongVelocity(FlyingInput input)
{
    const float age = time - input.positionAndBirth.w;
    const float3 flight = FlightDirection(input, age);
    const float2 upright = Normalized(float2(flight.z, -flight.x));
    const float4 turn = TurnTo(float3(upright.x, 0.0, upright.y), flight.y);
    return FinishAsset(input, age, Combine(turn, facingTurn));
}

// Its width points where it flies.
VertexOutput AssetQuadSidewaysAlongVelocity(FlyingInput input)
{
    const float age = time - input.positionAndBirth.w;
    const float3 flight = FlightDirection(input, age);
    const float2 upright = Normalized(float2(-flight.z, flight.y));
    return FinishAsset(input, age, TurnTo(float3(0.0, upright), flight.x));
}
