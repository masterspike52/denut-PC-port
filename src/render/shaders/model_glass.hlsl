#include "model_lighting.hlsli"

// Glass that bends what's behind it, which the frame's picture has.

Texture2D<float4> behind : register(t2);
SamplerState behindSampler_linear : register(s2);

// Which way the glass bends the view, and the constant with how: from the clip space to the picture, strength, opacity.
float3 Behind(float4 position, float3 direction, float4 bending)
{
    const float w = 1.0 / dot(position, c[27]);
    const float2 place = float2(dot(position, c[24]), dot(position, c[25])) * w * bending.xy + bending.x;
    // The screen is drawn in two tiles, and nothing bends where they meet.
    const float seam = saturate(10.0 * abs(place.y - 0.53333336));
    const float2 across = float2(dot(direction, ViewRow(0).xyz) * -1.0, dot(direction, ViewRow(1).xyz));

    float2 size;
    behind.GetDimensions(size.x, size.y);
    const float2 bent = place + across * seam * w * bending.z;
    return Arranged(behind.Sample(behindSampler_linear, bent + 0.5 / size), 2).xyz;
}

float4 Glass(float4 colour, float4 position, float3 direction, float4 bending)
{
    colour.xyz = lerp(Behind(position, direction, bending), colour.xyz, colour.w);
    colour.w = bending.w;
    return Tested(Expose(colour));
}

float4 Tinted(float4 colour)
{
    return float4(Switch(129) ? colour.xyz * tint.xyz : colour.xyz, colour.w);
}

Texture2D<float4> firstImage : register(t0);
Texture2D<float4> secondImage : register(t1);
SamplerState firstSampler : register(s0);
SamplerState secondSampler : register(s1);

// Without the eye, the game reads the start of the first image's ramp and bends the view by that colour.
float4 Unlit(PixelInput input) : SV_Target0
{
    const float3 rim = c[6].xyz * Arranged(firstImage.Sample(firstSampler, 0.0), 0).xyz;
    return Glass(Tinted(c[5]) + float4(rim, 0.0), input.texcoord0, rim, c[7]);
}

// The second image mirrors the surroundings, and what's bright in it is less clear.
float4 Lit(PixelInput input) : SV_Target0
{
    const float3 normal = SafeNormalize(input.texcoord1.xyz);
    const float3 toEye = SafeNormalize(eye - input.texcoord0.xyz);
    const float gloss = c[0].x;
    Lighting lighting = (Lighting)0;
    AddSun(lighting, normal, toEye, gloss, 1.0);
    AddNearLights(lighting, input.texcoord0.xyz, normal, toEye, gloss);
    AddFill(lighting, normal);

    const float facing = dot(normal, toEye);
    const float3 mirrored = normal - 2.0 * facing * toEye;
    const float2 sphere = float2(dot(mirrored, ViewRow(0).xyz), dot(mirrored, ViewRow(1).xyz)) * 0.5 + 0.5;
    const float3 surroundings = Arranged(secondImage.Sample(secondSampler, sphere), 1).xyz * c[5].xyz;
    const float3 rim = Arranged(firstImage.Sample(firstSampler, saturate(facing)), 0).xyz;

    float4 colour = Tinted(c[6]);
    colour.xyz *= lighting.diffuse;
    colour.xyz += lighting.gleam * c[5].xyz + c[7].x * surroundings + c[8].xyz * rim;
    colour.w += dot(saturate(surroundings * c[7].y - c[7].z), 1.0 / 3.0);
    return Glass(colour, input.texcoord0, toEye, c[9]);
}

// ---- With bumps halfway between those of two images.

struct Bumps
{
    float3 normal;    // in the world
    float3 direction; // what the bumps alone turn
};

Bumps FindBumps(PixelInput input)
{
    const float2 first = Arranged(firstImage.Sample(firstSampler, input.texcoord0.xy), 0).xy;
    const float2 second = Arranged(secondImage.Sample(secondSampler, input.texcoord1.xy), 1).xy;
    float3 bumped;
    bumped.xy = lerp(first, second, 0.5) * 2.0 - 1.0;
    bumped.z = sqrt(abs(1.0 - dot(bumped.xy, bumped.xy)));
    const float3x3 frame = float3x3(input.texcoord4.xyz, input.texcoord5.xyz, input.texcoord3.xyz);

    Bumps bumps;
    bumps.normal = SafeNormalize(mul(frame, bumped));
    bumps.direction = mul(frame, float3(SafeNormalize(bumped).xy, 0.0));
    return bumps;
}

float4 BumpedUnlit(PixelInput input) : SV_Target0
{
    return Glass(Tinted(c[5]), input.texcoord2, FindBumps(input).direction, c[6]);
}

float4 BumpedShadowed(PixelInput input) : SV_Target0
{
    const Bumps bumps = FindBumps(input);
    const float3 position = input.texcoord2.xyz;
    const float3 toEye = SafeNormalize(eye - position);
    const float gloss = c[0].x;
    Lighting lighting = (Lighting)0;
    float shadowDepth;
    AddSun(lighting, bumps.normal, toEye, gloss, SunVisibility(position, input.position.xy, 1, shadowDepth));
    AddNearLights(lighting, position, bumps.normal, toEye, gloss);
    AddFill(lighting, bumps.normal);

    float4 colour = Tinted(c[6]);
    colour.xyz = colour.xyz * lighting.diffuse + lighting.gleam * c[5].xyz;
    // The game has that depth where the position's w should be, which moves what's behind a little.
    return Glass(colour, float4(position, shadowDepth), bumps.direction, c[7]);
}
