#ifndef DENUT_SHINE_HLSLI
#define DENUT_SHINE_HLSLI

// How a surface mirrors what's around it, as model_shine.hlsl writes it and reflections.hlsl reads it: in a texture with
// ten bits for each of red, green and blue.
struct Shine
{
    float3 normal;  // in the eye's space, with z going away from it
    float strength; // 0 where nothing is mirrored
    float polish;   // from 0 for a blur to 1 for a mirror
};

static const float kShineSteps = 31.0;

float2 Folded(float2 v)
{
    return (1.0 - abs(v.yx)) * (v >= 0.0 ? 1.0 : -1.0);
}

// hasPicture says that the strength is that of the game's picture of the surroundings, which rays take the place of.
float4 PackShine(Shine shine, bool hasPicture)
{
    const float3 n = shine.normal / max(dot(abs(shine.normal), 1.0), 1e-6);
    const float2 flat = n.z >= 0.0 ? n.xy : Folded(n.xy);
    const float both = round(saturate(shine.strength) * kShineSteps) * (kShineSteps + 1.0) +
                       round(saturate(shine.polish) * kShineSteps);
    return float4(flat * 0.5 + 0.5, both / 1023.0, hasPicture ? 1.0 : 0.0);
}

Shine UnpackShine(float3 packed)
{
    Shine shine;
    const float both = round(packed.z * 1023.0);
    shine.strength = floor(both / (kShineSteps + 1.0)) / kShineSteps;
    shine.polish = fmod(both, kShineSteps + 1.0) / kShineSteps;
    const float2 flat = packed.xy * 2.0 - 1.0;
    const float depth = 1.0 - abs(flat.x) - abs(flat.y);
    shine.normal = normalize(float3(depth >= 0.0 ? flat : Folded(flat), depth));
    return shine;
}

#endif
