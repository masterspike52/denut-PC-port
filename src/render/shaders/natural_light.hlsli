#ifndef DENUT_NATURAL_LIGHT_HLSLI
#define DENUT_NATURAL_LIGHT_HLSLI

// The game adds light up in the brightness that a screen shows. The RTX options' overhaul adds up the light itself, and
// only then has it look as a camera would take it.
struct NaturalLight // render::NaturalLight
{
    float3 sun;     // or the moon
    float lamps;    // times theirs
    float exposure;
    float whiter;   // how soon the brightest light gets to white
    float most;     // what the brightest light multiplies a colour by
    float rest;     // times the game's light from everywhere, where rays don't know better
    float bumps;    // how much a surface's bumps show in the light from around
    float gleam;    // times highlights
    float relief;   // in metres, how much higher a texture's bright places are than its dark ones
    float contrast; // 1 for none more than the light has
};

float3 LightOf(float3 shown)
{
    return pow(max(shown, 0.0), 2.2);
}

// exposure is what rays.hlsl's Meter found, as natural's own is only what that aims for.
float3 ShownLight(float3 light, float exposure, NaturalLight natural)
{
    const float3 taken = max(light, 0.0) * exposure;
    return pow(abs(taken * (1.0 + taken * natural.whiter) / (1.0 + taken)), natural.contrast / 2.2) * natural.most;
}

#endif
