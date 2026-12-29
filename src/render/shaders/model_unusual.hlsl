#include "model_lighting.hlsli"

// Surfaces of the models that the layers of model.hlsl can't describe.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);
Texture2D<float4> paint : register(t11);
SamplerState paintSampler : register(s11);

float3 Painted(float3 colour, float2 place, float4 amounts)
{
    if (!(amounts.x > 0.0))
        return colour;
    return colour * amounts.y + Arranged(paint.Sample(paintSampler, place), 11).xyz * amounts.x;
}

Lighting FindLight(float3 position, float3 normal, float3 toEye, float2 pixel)
{
    const float gloss = c[0].x;
    Lighting lighting = (Lighting)0;
    FindRays(position, pixel);
    AddSun(lighting, normal, toEye, gloss, 1.0);
    AddNearLights(lighting, position, normal, toEye, gloss);
    AddFill(lighting, normal);
    return lighting;
}

// ---- Turns into a second image while it fades away in the pattern of a mask and of a volume that changes.

Texture2DArray<float4> smoke : register(t1);
Texture2D<float4> secondImage : register(t2);
Texture2D<float4> fadeMask : register(t3);
Texture2D<float4> rimColours : register(t4);
Texture2D<float4> rimRamp : register(t5);
SamplerState smokeSampler : register(s1);
SamplerState secondSampler : register(s2);
SamplerState fadeSampler : register(s3);
SamplerState rimColourSampler : register(s4);
SamplerState rimRampSampler : register(s5);

float4 Fading(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float faded = c[0].x;
    const float smokeDepth = c[0].z;
    float4 colour = Arranged(image.Sample(imageSampler, place), 0) * c[6] + c[7];
    colour.xyz = lerp(colour.xyz, Arranged(secondImage.Sample(secondSampler, place), 2).xyz, saturate(faded));
    colour.xyz = Painted(colour.xyz, place, paintAmounts);
    const float left = saturate(Arranged(fadeMask.Sample(fadeSampler, input.texcoord2.xy), 3).x - faded);
    colour.w = SampleStack(smoke, smokeSampler, float3(input.texcoord1.xy, smokeDepth), 1).w * left;
    if (Switch(129))
        colour = float4(colour.xyz * tint.xyz, tint.w);
    else
        colour.w *= c[50].x;

    // The game has the mask where the direction's x should be, so the rim moves while it fades.
    const float facing = saturate(dot(SafeNormalize(input.texcoord4.xyz), float3(left, input.texcoord3.yz)));
    const float3 rim = Arranged(rimRamp.Sample(rimRampSampler, facing), 5).xyz;
    colour += float4(rim * Arranged(rimColours.Sample(rimColourSampler, place), 4).xyz, 1.0);
    return Tested(Expose(colour));
}

// ---- With the vertices' colours, a rim and an amount of paint of its own.

Texture2D<float4> ramp : register(t1);
SamplerState rampSampler : register(s1);

float4 OwnPaint(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float3 position = input.texcoord1.xyz;
    const float3 normal = SafeNormalize(input.texcoord2.xyz);
    const float3 toEye = SafeNormalize(eye - position);
    const Lighting lighting = FindLight(position, normal, toEye, input.position.xy);

    float3 colour = Arranged(image.Sample(imageSampler, place), 0).xyz * input.colour0.xyz;
    colour = Painted(colour, place, c[12]);
    if (Switch(129))
        colour *= tint.xyz;
    const float3 rim = Arranged(ramp.Sample(rampSampler, saturate(dot(normal, toEye))), 1).xyz;
    colour = colour * lighting.diffuse + lighting.gleam * c[5].xyz + c[7].xyz * rim;
    return Tested(Expose(float4(colour, c[6].w * input.colour0.w + rim.x)));
}

// ---- Shiny and clear, with a picture on it that shines by itself and says where it's solid.

Texture2D<float4> surroundings : register(t1);
SamplerState surroundingSampler : register(s1);

float4 ShiningPicture(PixelInput input) : SV_Target0
{
    const float3 position = input.texcoord1.xyz;
    const float3 normal = SafeNormalize(input.texcoord2.xyz);
    const float3 toEye = SafeNormalize(eye - position);
    const Lighting lighting = FindLight(position, normal, toEye, input.position.xy);

    float4 colour = c[6];
    float3 shining = 0.0;
    if (Switch(129))
    {
        colour = float4(colour.xyz * tint.xyz, tint.w);
    }
    else
    {
        const float4 picture = Arranged(image.Sample(imageSampler, input.texcoord0.xy), 0);
        colour.w *= dot(picture.xyz, c[10].xyz);
        shining = picture.xyz * c[11].xyz + c[12].xyz;
    }

    const float3 mirrored = normal - 2.0 * dot(normal, toEye) * toEye;
    const float2 sphere = float2(dot(mirrored, ViewRow(0).xyz), dot(mirrored, ViewRow(1).xyz)) * 0.5 + 0.5;
    float3 reflected = Arranged(surroundings.Sample(surroundingSampler, sphere), 1).xyz;
    reflected = (reflected * c[8].xyz + c[9].xyz) * c[5].xyz;

    colour.xyz = colour.xyz * lighting.diffuse + lighting.gleam * c[5].xyz + c[7].x * reflected + shining;
    colour.w += dot(saturate(reflected * c[7].y - c[7].z), 1.0 / 3.0);
    return Tested(Expose(colour));
}
