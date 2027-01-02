#include "model_constants.hlsli"
#include "shine.hlsli"

// What of a model's surface mirrors the scene, for reflections.hlsl. Any model is drawn with it a second time, with only
// what render::WorkOutShine leaves of its material.
static const uint kReads = 6;

static const uint kAllReads = 10; // model.hlsl's

Texture2D<float4> flatTextures[kAllReads] : register(t0);
TextureCube<float4> cubeTextures[kAllReads] : register(t16);
SamplerState materialSamplers[kAllReads] : register(s0);

// render::ShineMaterial. Each sum is of a read's four components times these, and the number.
cbuffer ShineMaterial : register(b2)
{
    uint2 places; // a byte for each read: the interpolator, then two of its components
    uint2 slots;  // in bytes: the reads of the five sums, the normal's interpolator, whether there are bumps, the reads used
    float4 highlightScale;
    float4 surroundingsScale;
    float4 bumpsScale[2];
    float4 moreScale[2];
    float4 maskScale;
    float highlightNumber;
    float surroundingsNumber;
    float maskNumber;
    float polish;
    float2 bumpsNumber;
    float2 moreNumber;
    float blends; // 1 when the second bumps take the first ones' place by the mask, 0 when they're added
    uint picture; // 1 + the read that's the game's picture of the surroundings, and 0x100 for a cube, or 0
    float opacity; // about how much glass covers of what's behind it
    float unused;
    float4 pictureTint; // what the material multiplies it by
};

uint Byte(uint2 words, uint index)
{
    return words[index / 4] >> (index % 4 * 8) & 0xFF;
}

float2 PlaceOf(PixelInput input, uint index)
{
    const uint place = Byte(places, index);
    const uint number = place & 3;
    const float4 from = number == 0 ? input.texcoord0 : number == 1 ? input.texcoord1 : input.texcoord2;
    return float2(from[place >> 2 & 3], from[place >> 4 & 3]);
}

float4 Picked(float4 reads[kReads], uint slot)
{
    float4 value = 0.0;
    [unroll]
    for (uint i = 0; i < kReads; ++i)
        value = slot == i ? reads[i] : value;
    return value;
}

float3 NormalOf(PixelInput input, float4 reads[kReads])
{
    const uint from = Byte(slots, 5);
    const float3 last = from == 1   ? input.texcoord1.xyz
                        : from == 2 ? input.texcoord2.xyz
                        : from == 3 ? input.texcoord3.xyz
                                    : input.texcoord4.xyz;
    float3 normal = last;
    [branch]
    if (Byte(slots, 6))
    {
        const float3 first = from == 2 ? input.texcoord3.xyz : from == 3 ? input.texcoord4.xyz : input.texcoord5.xyz;
        const float3 second = from == 2 ? input.texcoord4.xyz : from == 3 ? input.texcoord5.xyz : input.texcoord6.xyz;
        const float4 bumps = Picked(reads, Byte(slots, 2));
        const float4 more = Picked(reads, Byte(slots, 3));
        const float mask = dot(Picked(reads, Byte(slots, 4)), maskScale) + maskNumber;
        float3 bumped;
        bumped.xy = (float2(dot(bumps, bumpsScale[0]), dot(bumps, bumpsScale[1])) + bumpsNumber) * (1.0 - blends * mask) +
                    (float2(dot(more, moreScale[0]), dot(more, moreScale[1])) + moreNumber) * mask;
        bumped.z = sqrt(abs(1.0 - dot(bumped.xy, bumped.xy)));
        normal = float3(dot(first, bumped), dot(second, bumped), dot(last, bumped));
    }
    return Normalized(normal);
}

// cover is how much there is of the game's picture of the surroundings, which is blended with the rest.
float4 ShineOf(PixelInput input, float cover)
{
    const uint used = Byte(slots, 7);
    float4 reads[kReads];
    [unroll]
    for (uint i = 0; i < kReads; ++i)
    {
        reads[i] = 0.0;
        [branch]
        if (used >> i & 1)
            reads[i] = Arranged(flatTextures[i].Sample(materialSamplers[i], PlaceOf(input, i)), i);
    }

    const float highlight = dot(Picked(reads, Byte(slots, 0)), highlightScale) + highlightNumber;
    const float surroundings =
        cover * saturate(dot(Picked(reads, Byte(slots, 1)), surroundingsScale) + surroundingsNumber);
    const float gleam = saturate(2.0 * sqrt(max(highlight, 0.0))) * polish; // most of the game's highlights are dark
    const float3 normal = NormalOf(input, reads);
    Shine shine;
    shine.normal = float3(dot(normal, ViewRow(0).xyz), dot(normal, ViewRow(1).xyz), -dot(normal, ViewRow(2).xyz));
    shine.strength = any(normal) ? max(gleam, surroundings) : 0.0;
    shine.polish = surroundings > gleam ? max(polish, 0.75) : polish;
    return PackShine(shine, picture && surroundings > gleam);
}

// Some metals only have their colour from the picture, so its hue as a whole is that of what they mirror.
float4 TintOf()
{
    static const float kLeast = 100.0; // more levels than any texture has
    float3 colour = 0.0;
    [unroll]
    for (uint i = 0; i < kAllReads; ++i)
    {
        [branch]
        if ((picture & 0xFF) == i + 1)
        {
            [unroll]
            for (int side = -1; side <= 1; side += 2)
            {
                [branch]
                if (picture >> 8)
                {
                    const float3 along = float(side) * float3(1.0, 0.5, 0.5);
                    colour += Arranged(cubeTextures[i].SampleLevel(materialSamplers[i], along.xyz, kLeast), i).xyz;
                    colour += Arranged(cubeTextures[i].SampleLevel(materialSamplers[i], along.yxz, kLeast), i).xyz;
                    colour += Arranged(cubeTextures[i].SampleLevel(materialSamplers[i], along.yzx, kLeast), i).xyz;
                }
                else
                {
                    const float2 place = 0.5 + float(side) * float2(0.15, 0.15);
                    colour += Arranged(flatTextures[i].SampleLevel(materialSamplers[i], place, kLeast), i).xyz;
                    colour += Arranged(flatTextures[i].SampleLevel(materialSamplers[i], float2(place.x, 1.0 - place.y), kLeast), i).xyz;
                }
            }
        }
    }
    const float most = max(colour.x, max(colour.y, colour.z));
    return float4((most > 0.0 ? colour / most : 1.0) * pictureTint.xyz, 1.0);
}

float4 main(PixelInput input, out float4 hue : SV_Target1) : SV_Target0
{
    hue = TintOf();
    return ShineOf(input, 1.0);
}

// Glass isn't in the scene's depths, so it brings its own.
float4 WithDepth(PixelInput input, out float4 hue : SV_Target1, out float depth : SV_Target2) : SV_Target0
{
    hue = TintOf();
    depth = input.position.z;
    return ShineOf(input, opacity);
}
