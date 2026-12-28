#include "particles_sprite.hlsli"

// The particles with a velocity and an acceleration of their own, and a size that stays.

struct AcceleratedInput
{
    float4 positionAndSize : POSITION0;
    float4 velocityAndAlpha : TEXCOORD0;     // the alpha at its birth
    float4 accelerationAndAlpha : TEXCOORD1; // and at its death
    float2 birthAndDeath : TEXCOORD2;
    uint corner : SV_VertexID;
};

struct MovedParticle
{
    float3 world;
    float size;
    float age;
    float used; // the part of its life that's over
    bool isDead;
};

MovedParticle Move(AcceleratedInput input)
{
    const float birth = input.birthAndDeath.x;
    const float death = input.birthAndDeath.y;
    MovedParticle particle;
    particle.age = time - birth;
    particle.world = input.positionAndSize.xyz + input.velocityAndAlpha.xyz * particle.age +
                     input.accelerationAndAlpha.xyz * 0.5 * particle.age * particle.age;
    particle.size = input.positionAndSize.w;
    particle.used = particle.age / (death - birth);
    particle.isDead = time >= death;
    return particle;
}

float Alpha(AcceleratedInput input, MovedParticle particle)
{
    return FadedAlpha(particle.used, input.velocityAndAlpha.w, input.accelerationAndAlpha.w) * Flicker(particle.age);
}

SpriteOutput HardEdged(AcceleratedInput input, bool isShadowed)
{
    SpriteOutput output = Dropped();
    const MovedParticle particle = Move(input);
    if (!particle.isDead)
    {
        output = PlaceSprite(particle.world, particle.size);
        output.vertex.texcoord0.xyz = isShadowed ? brightness * Sunlit(particle.world) : brightness;
        output.vertex.texcoord0.w = Alpha(input, particle);
    }
    PlaceCorner(input.corner, output.pointSize, output.vertex);
    return output;
}

SpriteOutput SoftEdged(AcceleratedInput input, bool isShadowed)
{
    SpriteOutput output = Dropped();
    const MovedParticle particle = Move(input);
    if (!particle.isDead)
    {
        output = PlaceSprite(particle.world, particle.size);
        output.vertex.texcoord0.x = ViewDepth(particle.world);
        output.vertex.texcoord0.y = Alpha(input, particle);
        output.vertex.texcoord0.z = isShadowed ? brightness * Sunlit(particle.world) : brightness;
    }
    PlaceCorner(input.corner, output.pointSize, output.vertex);
    return output;
}

SpriteOutput PosVelAccel(AcceleratedInput input)
{
    return HardEdged(input, false);
}

SpriteOutput PosVelAccelShadowed(AcceleratedInput input)
{
    return HardEdged(input, true);
}

SpriteOutput PosVelAccelSoftEdged(AcceleratedInput input)
{
    return SoftEdged(input, false);
}

SpriteOutput PosVelAccelSoftEdgedShadowed(AcceleratedInput input)
{
    return SoftEdged(input, true);
}

// The pixel shader needs to know where on the screen the point is and how large, as it moves what's behind it.
SpriteOutput Perturbation(AcceleratedInput input)
{
    SpriteOutput output = Dropped();
    const MovedParticle particle = Move(input);
    if (!particle.isDead)
    {
        output = PlaceSprite(particle.world, particle.size);
        const float4 position = ToPicture(mul(Rows4(kScreenRow), float4(particle.world, 1.0)));
        output.vertex.texcoord0.xyz = 1.0;
        output.vertex.texcoord0.w = lerp(input.velocityAndAlpha.w, input.accelerationAndAlpha.w, particle.used);
        output.vertex.texcoord1.xy = position.xy / position.w;
        output.vertex.texcoord1.z = output.pointSize;
    }
    PlaceCorner(input.corner, output.pointSize, output.vertex);
    return output;
}
