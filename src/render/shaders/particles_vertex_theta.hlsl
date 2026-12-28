#include "particles_sprite.hlsli"

// The particles that turn: they have a velocity that is dragged, fall, and change their size.

static const float kLargestSize = 50.0;          // of a byte with a size
static const float kSpinPerStep = 0.07421085;    // 3 pi over 127
static const float kNoSpin = 127.0;

static const uint kSoftEdged = 1;
static const uint kShadowed = 2;
static const uint kFourFrame = 4;
static const uint kWobbling = 8;

static float4 wobbleReach = c[211];
static float4 wobbleRates = c[212];

// A spin that changes, all in parts of the particle's life. It's either speeding up or slowing down during the ramp.
static float rampStart = c[213].x;
static float rampScale = c[213].y; // 1 / the ramp's length
static float rampFirstSpeed = c[213].w;
static float rampLength = c[214].x;
static float steadyStart = c[214].y;
static float steadyLength = c[214].z;
static float rampChange = c[214].w;

struct ThetaInput
{
    float3 position : POSITION0;
    uint4 sizesAndTurn : TEXCOORD0; // the first size, the last, the angle and the spin
    float4 velocityAndLife : TEXCOORD1;
    float2 alphas : TEXCOORD2; // at its birth and its death
    float birth : TEXCOORD3;
    uint corner : SV_VertexID;
};

struct ColouredInput
{
    float3 position : POSITION0;
    uint4 sizesAndTurn : TEXCOORD0;
    float4 velocityAndLife : TEXCOORD1;
    float4 colour : COLOR0;
    float birth : TEXCOORD2;
    uint corner : SV_VertexID;
};

struct RingInput
{
    float3 position : POSITION0;
    uint4 sizesAndTurn : TEXCOORD0;
    float4 velocityAndLife : TEXCOORD1;
    float4 colour : COLOR0;
    float birth : TEXCOORD2;
    int packedAxis : NORMAL0; // 10, 11 and 11 bits
    float2 axisMotion : TEXCOORD3;
    uint corner : SV_VertexID;
};

struct ThetaParticle
{
    float3 position;
    float3 velocity;
    float2 sizes;
    float angle;
    float spin; // radians a second
    float birth;
    float life;
    float age;
};

ThetaParticle ReadParticle(float3 position, uint4 sizesAndTurn, float4 velocityAndLife, float birth)
{
    ThetaParticle particle;
    particle.position = position;
    particle.velocity = velocityAndLife.xyz;
    particle.sizes = float2(sizesAndTurn.xy) * (kLargestSize / 255.0);
    particle.angle = float(sizesAndTurn.z) * (kTwoPi / 255.0);
    particle.spin = (float(sizesAndTurn.w) - kNoSpin) * kSpinPerStep;
    particle.birth = birth;
    particle.life = velocityAndLife.w;
    particle.age = time - birth;
    return particle;
}

bool IsDead(ThetaParticle particle)
{
    return time >= particle.birth + particle.life;
}

// How long it would have to turn at its full spin to get as far.
float RampedTime(float age, float life)
{
    const float sinceStart = age - rampStart * life;
    const float ramping = min(max(sinceStart, 0.0), rampLength * life);
    const float steady = min(max(age - steadyStart * life, 0.0), steadyLength * life);
    const float averageSpeed = abs(rampFirstSpeed - rampChange * saturate(sinceStart * rampScale / life));
    return ramping * averageSpeed + steady;
}

// The sine and cosine of its angle.
float2 Turn(ThetaParticle particle, float turningTime)
{
    if (Switch(3))
        turningTime = RampedTime(particle.age, particle.life);
    float2 turn;
    sincos(particle.angle + particle.spin * turningTime, turn.x, turn.y);
    return turn;
}

// The turn that makes the point's top look where the particle flies on the screen.
float2 TurnAlongVelocity(ThetaParticle particle)
{
    const float3 velocity = particle.velocity - float3(0.0, gravity * particle.age, 0.0);
    const float2 way = Normalized(float2(dot(velocity, screenRight), dot(velocity, screenUp)));
    const float sine = sin(RoughAcos(way.y));
    return float2(way.x > 0.0 ? -sine : sine, way.y);
}

// How far the point is between its frame and the next, and where the two are in a texture of two by two.
float4 FourFrames(float age)
{
    const float frame = age * framesPerSecond;
    const uint number = uint(frac(frame / 4.0) * 4.0);
    const float2 corner = float2(number & 1, number >> 1) * 0.5 - 0.25;
    const float nextRow = number == 1 || number == 2 ? 0.25 : -0.25;
    return float4(frac(frame), corner, nextRow);
}

struct ThetaSprite
{
    SpriteOutput output;
    float2 turn;
    float used;
    float depth;
    float brightness;
};

ThetaSprite MakeSprite(ThetaParticle particle, float3 shift, float turningTime, uint features)
{
    float3 world = particle.position + Dragged(particle.velocity, particle.age, drag) + shift;
    world.y -= halfGravity * particle.age * particle.age;

    ThetaSprite sprite;
    sprite.used = particle.age / particle.life;
    if (features & kWobbling)
    {
        // The game's soft-edged one has the drag in place of 1 / the life here.
        const float used = features & kSoftEdged ? particle.age * exp2(drag.y * particle.age) : sprite.used;
        world += Wobble(particle.birth, particle.age, used, wobbleReach, wobbleRates);
    }
    sprite.output = PlaceSprite(world, lerp(particle.sizes.x, particle.sizes.y, sprite.used));
    sprite.turn = Turn(particle, turningTime);
    if (!(features & (kFourFrame | kShadowed)) && Switch(2))
        sprite.turn = TurnAlongVelocity(particle);
    sprite.depth = ViewDepth(world);
    sprite.brightness = features & kShadowed ? brightness * Sunlit(world) : brightness;
    return sprite;
}

SpriteOutput FinishPlain(ThetaParticle particle, float2 alphas, uint features)
{
    // The game's four-frame and shadowed ones stand still, turned as far as they would be at the end.
    const float turningTime = features & (kFourFrame | kShadowed) ? particle.life : particle.age;
    const ThetaSprite sprite = MakeSprite(particle, 0.0, turningTime, features);
    SpriteOutput output = sprite.output;
    output.vertex.texcoord0.x = features & kSoftEdged ? sprite.depth : -sprite.turn.x;
    output.vertex.texcoord0.yz = sprite.turn;
    output.vertex.texcoord0.w = FadedAlpha(sprite.used, alphas.x, alphas.y) * Flicker(particle.age);
    if (features & kFourFrame)
        output.vertex.texcoord1 = FourFrames(particle.age);
    else
        output.vertex.texcoord1.x = sprite.brightness;
    return output;
}

SpriteOutput Plain(ThetaInput input, uint features)
{
    SpriteOutput output = Dropped();
    const ThetaParticle particle = ReadParticle(input.position, input.sizesAndTurn, input.velocityAndLife, input.birth);
    if (!IsDead(particle))
        output = FinishPlain(particle, input.alphas, features);
    PlaceCorner(input.corner, output.pointSize, output.vertex);
    return output;
}

SpriteOutput FinishColoured(ThetaParticle particle, float3 shift, float4 colour, uint features)
{
    const ThetaSprite sprite = MakeSprite(particle, shift, particle.age, features);
    SpriteOutput output = sprite.output;
    output.vertex.texcoord0.xyz = float3(-sprite.turn.x, sprite.turn);
    if (features & kFourFrame)
    {
        if (features & kSoftEdged)
            output.vertex.texcoord0.x = sprite.depth;
        output.vertex.texcoord1 = FourFrames(particle.age);
    }
    else if (features & kSoftEdged)
    {
        output.vertex.texcoord0.w = sprite.depth;
        output.vertex.texcoord1.x = sprite.brightness;
    }
    else
    {
        output.vertex.texcoord0.w = sprite.brightness;
    }
    output.vertex.colour0.xyz = colour.xyz * colourScale;
    output.vertex.colour0.w = FadedAlpha(sprite.used, colour.w, sharedEndAlpha) * Flicker(particle.age);
    return output;
}

SpriteOutput Coloured(ColouredInput input, uint features)
{
    SpriteOutput output = Dropped();
    const ThetaParticle particle = ReadParticle(input.position, input.sizesAndTurn, input.velocityAndLife, input.birth);
    if (!IsDead(particle))
        output = FinishColoured(particle, 0.0, input.colour, features);
    PlaceCorner(input.corner, output.pointSize, output.vertex);
    return output;
}

SpriteOutput ColouredRing(RingInput input, uint features)
{
    SpriteOutput output = Dropped();
    ThetaParticle particle = ReadParticle(input.position, input.sizesAndTurn, input.velocityAndLife, input.birth);
    if (!IsDead(particle))
    {
        const RingMotion ring = ReadRing(input.packedAxis, input.axisMotion);
        const float3 shift = MoveAlongRing(ring, particle.age, Switch(0), particle.velocity);
        output = FinishColoured(particle, shift, input.colour, features);
    }
    PlaceCorner(input.corner, output.pointSize, output.vertex);
    return output;
}

SpriteOutput Theta(ThetaInput input)
{
    return Plain(input, 0);
}

SpriteOutput ThetaSoftEdged(ThetaInput input)
{
    return Plain(input, kSoftEdged);
}

SpriteOutput ThetaShadowed(ThetaInput input)
{
    return Plain(input, kShadowed);
}

SpriteOutput ThetaSoftEdgedShadowed(ThetaInput input)
{
    return Plain(input, kSoftEdged | kShadowed);
}

SpriteOutput FourFrameTheta(ThetaInput input)
{
    return Plain(input, kFourFrame);
}

SpriteOutput FourFrameThetaSoftEdged(ThetaInput input)
{
    return Plain(input, kFourFrame | kSoftEdged);
}

SpriteOutput ThetaColoured(ColouredInput input)
{
    return Coloured(input, 0);
}

SpriteOutput ThetaColouredSoftEdged(ColouredInput input)
{
    return Coloured(input, kSoftEdged);
}

SpriteOutput ThetaColouredShadowed(ColouredInput input)
{
    return Coloured(input, kShadowed);
}

SpriteOutput ThetaColouredSoftEdgedShadowed(ColouredInput input)
{
    return Coloured(input, kSoftEdged | kShadowed);
}

SpriteOutput ThetaColouredWobble(ColouredInput input)
{
    return Coloured(input, kWobbling);
}

SpriteOutput ThetaColouredSoftEdgedWobble(ColouredInput input)
{
    return Coloured(input, kSoftEdged | kWobbling);
}

SpriteOutput FourFrameThetaColoured(ColouredInput input)
{
    return Coloured(input, kFourFrame);
}

SpriteOutput FourFrameThetaColouredSoftEdged(ColouredInput input)
{
    return Coloured(input, kFourFrame | kSoftEdged);
}

SpriteOutput ThetaColouredRing(RingInput input)
{
    return ColouredRing(input, 0);
}

SpriteOutput ThetaColouredRingSoftEdged(RingInput input)
{
    return ColouredRing(input, kSoftEdged);
}

SpriteOutput ThetaColouredRingShadowed(RingInput input)
{
    return ColouredRing(input, kShadowed);
}

SpriteOutput ThetaColouredRingSoftEdgedShadowed(RingInput input)
{
    return ColouredRing(input, kSoftEdged | kShadowed);
}

SpriteOutput FourFrameThetaColouredRing(RingInput input)
{
    return ColouredRing(input, kFourFrame);
}

SpriteOutput FourFrameThetaColouredRingSoftEdged(RingInput input)
{
    return ColouredRing(input, kFourFrame | kSoftEdged);
}
