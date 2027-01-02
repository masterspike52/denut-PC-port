#include "material.hlsli"
#include "model_lighting.hlsli"

// The surface of every model, from its material (src/render/material.h): texture reads, layers of them, and light.
// Working the material out for each pixel is slow, so this as it is only draws until the material's own version can.

Texture2D<float4> flatTextures[kMaterialReads] : register(t0);
TextureCube<float4> cubeTextures[kMaterialReads] : register(t16);
Texture2DArray<float4> volumeTextures[kMaterialReads] : register(t32);
SamplerState materialSamplers[kMaterialReads] : register(s0);

static float4 inputs[17];
static float3 normal = 0.0;
static float3 toEye = 0.0;
static float3 bumped = 0.0;     // the normal in the texture's space
static float3 longNormal = 0.0; // the bumped normal before it's normalized
static float recolourAmount = 0.0;
static float3 leftoverHues = 0.0;
static float3 leftoverShades = 0.0;

void ReadInputs(PixelInput input)
{
    inputs[0] = input.texcoord0;
    inputs[1] = input.texcoord1;
    inputs[2] = input.texcoord2;
    inputs[3] = input.texcoord3;
    inputs[4] = input.texcoord4;
    inputs[5] = input.texcoord5;
    inputs[6] = input.texcoord6;
    inputs[7] = input.texcoord7;
    inputs[8] = input.texcoord8;
    inputs[9] = input.texcoord9;
    inputs[10] = input.colour0;
    inputs[11] = input.colour1;
    inputs[12] = input.normal0;
    inputs[13] = input.normal1;
    inputs[14] = input.normal2;
    inputs[15] = input.tangent0;
    inputs[16] = input.binormal0;
    [unroll]
    for (uint i = 0; i < kMaterialReads; ++i)
        sources[i] = 0.0;
    sources[kFirstSource + kSourceVertexColour] = input.colour0;
    sources[kFirstSource + kSourceToEye] = 0.0;
    sources[kFirstSource + kSourceNormal] = 0.0;
    sources[kFirstSource + kSourceRecolour] = 1.0;
}

// The slot's colour: its hue varies a little with the mask's second channel.
void Recolour(float2 mask)
{
    recolourAmount = mask.x;
    [branch]
    if (!(mask.x > 0.0))
        return;
    const float hue = saturate(slotColour.x + mask.y * 0.1 - 0.05);
    const float saturation = slotColour.y;
    const float lightness = slotColour.z;
    const float brightest = lightness >= 0.5 ? lightness + saturation - lightness * saturation : (1.0 + saturation) * lightness;
    const float darkest = 2.0 * lightness - brightest;
    const float slope = 6.0 * (brightest - darkest);
    const float blueHue = hue - 1.0 / 3.0;
    const float3 hues = float3(frac(hue + 1.0 / 3.0), hue, blueHue > 0.0 ? blueHue : blueHue + 1.0);
    float3 colour = darkest + slope * hues;
    colour = hues >= 1.0 / 6.0 ? brightest : colour;
    colour = hues >= 0.5 ? darkest + slope * (2.0 / 3.0 - hues) : colour;
    colour = hues >= 2.0 / 3.0 ? darkest : colour;
    sources[kFirstSource + kSourceRecolour] = float4(1.0 + (colour - 1.0) * mask.x, 1.0);
    leftoverHues = hues - 2.0 / 3.0;
    leftoverShades = float3(1.0 - mask.x, slope, darkest);
}

float3 Direction(uint kind, uint input)
{
    if (kind == kDirectionNormal)
        return normal;
    if (kind == kDirectionToEye)
        return toEye;
    if (kind == kDirectionLongNormal)
        return longNormal;
    if (kind == kDirectionBumps)
        return bumped;
    return kind == kDirectionNormalizedInput ? SafeNormalize(inputs[input].xyz) : inputs[input].xyz;
}

float2 PlainPlace(MaterialRead read)
{
    const float4 from = inputs[read.input];
    return float2(from[read.components.x], from[read.components.y]);
}

// Both coordinates of a facing read, which its texture has a ramp for.
float FacingPlace(MaterialRead read)
{
    const float3 first = Direction(read.directions.x, read.directionInputs.x);
    float3 second;
    [branch]
    if (read.axis >> 8)
    {
        second = RunLayers(read.axis);
        if (read.axisDepth)
            second.z = inputs[read.axisDepth - 1].z;
    }
    else
        second = Direction(read.directions.y, read.directionInputs.y);
    if (read.leftover && recolourAmount > 0.0)
        second = read.leftover == kLeftoverHues ? leftoverHues : leftoverShades;
    if (read.paint && paintAmounts.x > 0.0)
        second = sources[read.paint - 1].xyz;
    const float facing = (first.x * second.x + first.y * second.y + (read.flat ? 0.0 : first.z * second.z)) * read.facingScale;
    return read.saturated ? saturate(facing) : facing;
}

// The reads whose places the vertices give, which the others can depend on.
void ReadPlainTextures(MaterialHeader material)
{
    [unroll]
    for (uint i = 0; i < kMaterialReads; ++i)
    {
        [branch]
        if (i < material.readCount)
        {
            const MaterialRead read = ReadAt(i);
            const float2 place = PlainPlace(read);
            [branch]
            if (read.kind == kReadPlain)
                sources[i] = Arranged(flatTextures[i].Sample(materialSamplers[i], place), i);
            else if (read.kind == kReadOverlay)
                sources[i] = Arranged(flatTextures[i].Sample(materialSamplers[i], place * 5.0 + clock.xy), i);
            else if (read.kind == kReadVolume)
            {
                const float depth = materialLayers[read.values].maskOffset.x;
                sources[i] = SampleStack(volumeTextures[i], materialSamplers[i], float3(place, depth), i);
            }
        }
    }
}

// A height moves these towards the eye.
void ReadParallaxTextures(MaterialHeader material)
{
    const float2 view = SafeNormalize(inputs[material.view].xyz).xy;
    [unroll]
    for (uint i = 0; i < kMaterialReads; ++i)
    {
        [branch]
        if (i < material.readCount && ReadKindAt(i) == kReadParallax)
        {
            const MaterialRead read = ReadAt(i);
            const MaterialLayer values = LayerAt(read.values);
            const float height = LayerTerm(values.term, values.termScale, values.termOffset).x;
            const float2 place = PlainPlace(read) + view * (height * values.maskScale.xy + values.maskOffset.xy);
            sources[i] = Arranged(flatTextures[i].Sample(materialSamplers[i], place), i);
        }
    }
}

void FindNormal(MaterialHeader material)
{
    [branch]
    if (material.rows.x == kNoIndex)
    {
        if (material.normal != kNoIndex)
            normal = SafeNormalize(inputs[material.normal].xyz);
    }
    else
    {
        bumped.xy = RunLayers(material.bumps).xy;
        bumped.z = sqrt(abs(1.0 - dot(bumped.xy, bumped.xy)));
        [branch]
        if (material.slopes >> 8)
            bumped.xy += RunLayers(material.slopes).xy;
        longNormal = float3(dot(inputs[material.rows.x].xyz, bumped), dot(inputs[material.rows.y].xyz, bumped),
                            dot(inputs[material.rows.z].xyz, bumped));
        normal = SafeNormalize(longNormal);
    }
    sources[kFirstSource + kSourceNormal] = float4(normal, 0.0);
}

static float2 places[kMaterialReads]; // of those below

void FindPlace(uint index)
{
    const MaterialRead read = ReadAt(index);
    [branch]
    if (read.kind == kReadFacing)
        places[index] = FacingPlace(read);
}

void ReadDirectedTextures(MaterialHeader material)
{
    const float3 mirrored = normal - 2.0 * dot(normal, toEye) * toEye;
    const float2 sphere = float2(dot(mirrored, ViewRow(0).xyz), dot(mirrored, ViewRow(1).xyz)) * 0.5 + 0.5;
    const float3 bounced = (2.0 * dot(normal, toEye) * normal - toEye) * float3(1.0, 1.0, -1.0);
    uint i;
    [unroll]
    for (i = 0; i < kMaterialReads; ++i)
        places[i] = sphere;
    EACH_READ(material.readCount, FindPlace)
    [unroll]
    for (i = 0; i < kMaterialReads; ++i)
    {
        [branch]
        if (i < material.readCount)
        {
            const uint kind = ReadKindAt(i);
            [branch]
            if (kind == kReadCube)
                sources[i] = Arranged(cubeTextures[i].Sample(materialSamplers[i], bounced), i);
            else if (kind == kReadMirror || kind == kReadFacing)
                sources[i] = Arranged(flatTextures[i].Sample(materialSamplers[i], places[i]), i);
        }
    }
}

static Lighting lighting = (Lighting)0;
static float sunShare = 0.0; // the most of the sun's light in any part of the surface
static bool showsSun = false;

void FindSunShare(uint index)
{
    const uint light = PartAt(index).light;
    showsSun = showsSun || light == kLightSunlight;
    if (light == kLightDiffuse)
        sunShare = max(sunShare, lighting.sunFacing);
    else if (light == kLightHighlight)
        sunShare = max(sunShare, lighting.sunGleam);
}

// Whether a shadow would be seen: what faces away from the sun needs none.
bool SunShows(MaterialHeader material)
{
    const float kLeastSeen = 1.0 / 4096.0;
    EACH_PART(material.partCount, FindSunShare)
    if (material.gleams)
        sunShare = max(sunShare, lighting.sunGleam);
    return showsSun || sunShare > kLeastSeen;
}

static float height = 0.0; // how bright the surface's own colours are

void FindHeight(uint index)
{
    const MaterialPart part = PartAt(index);
    if (part.light == kLightDiffuse)
        height += dot(RunLayers(part.layers), float3(0.3, 0.6, 0.1));
}

// With the RTX options' overhaul, what's painted onto a surface stands out from it as much as its brightness suggests.
void AddRelief(MaterialHeader material, float3 position)
{
#ifndef __spirv__
    const float kSteepest = 0.8;
    EACH_PART(material.partCount, FindHeight)
    const float3 right = ddx(position);
    const float3 down = ddy(position);
    const float2 change = float2(ddx(saturate(height)), ddy(saturate(height))) * natural.relief;
    const float3 first = cross(down, normal);
    const float3 second = cross(normal, right);
    const float area = dot(right, first);
    float3 slope = (change.x * first + change.y * second) * (area < 0.0 ? -1.0 : 1.0) / max(abs(area), 1e-12);
    slope *= min(kSteepest / max(length(slope), 1e-6), 1.0);
    normal = SafeNormalize(normal - slope);
#endif
}

void FindLight(MaterialHeader material, float2 pixel)
{
    const float3 position = inputs[material.position].xyz;
    [branch]
    if (IsNatural())
        AddRelief(material, position);
    const MaterialLayer values = LayerAt(material.gloss);
    float gloss = values.maskOffset.x;
    if (material.roughnessPower != 0.0)
    {
        // Without a least roughness the highlights could end up as no number.
        const float roughness = max(LayerTerm(values.term, values.termScale, values.termOffset).x, 1e-6);
        gloss *= exp2(material.roughnessPower * log2(roughness));
    }
    FindRays(position, pixel);
    AddSun(lighting, normal, toEye, gloss, 1.0);
    [branch]
    if (material.shadowed && SunShows(material))
        ShadeSun(lighting, SunVisibility(position, pixel, material.biases));
    [branch]
    if (material.nearLit)
        AddNearLights(lighting, position, normal, toEye, gloss);
    AddFill(lighting, normal);
}

float4 Overlaid(float4 colour, float4 overlay)
{
    colour.xyz = colour.xyz * (1.0 - overlay.w) + overlay.xyz * overlay.w;
    colour.w += clock.z * overlay.w;
    return colour;
}

static bool tinted = false;
static float4 surface = 0.0;
static float3 painted = 0.0; // the surface's own colours, before any light falls on them
static float3 unlit = 0.0;   // what's there without any light

void AddPart(uint index)
{
    const MaterialPart part = PartAt(index);
    if (part.tint == (tinted ? kTintRemoves : kTintAdds))
        return;
    float3 value = RunLayers(part.layers);
    const float3 seen = part.tint == kTintColours && tinted ? value * tint.xyz : value;
    if (part.light == kLightDiffuse)
        painted += seen;
    else if (part.light == kLightNone)
        unlit += seen;
    if (part.light == kLightDiffuse)
        value *= lighting.diffuse;
    else if (part.light == kLightHighlight)
        value *= lighting.gleam;
    else if (part.light == kLightSunlight)
        value *= lighting.sunlight;
    if (part.tint == kTintColours && tinted)
        value *= tint.xyz;
    if (part.light == kLightGlow)
        surface.w += dot(saturate(value), 1.0 / 3.0);
    else if (part.light == kLightOpacity)
        surface.w += value.x;
    else
        surface.xyz += value;
}

// With the RTX options' glow, what the game only blurs for its bloom shines by itself, however dark it is around it. It
// gets no brighter than its hue allows.
float4 Shining(float4 colour)
{
#ifndef __spirv__
    const float kFully = 0.2; // the opacity from which on all of a solid surface shines
    const float kSolidBloom = 0.75; // of what it was, so that the brighter colour's own edges still show
    const float kSeeThroughOpacity = 0.1;
    const bool isSolid = glowing > 0.0;
    const float share = isSolid ? saturate(colour.w / kFully) : 1.0;
    const float3 shine = isSolid ? max(painted, 0.0) + max(unlit, 0.0) : max(unlit, 0.0);
    const float most = max(max(shine.x, shine.y), max(shine.z, 1e-3));
    colour.xyz = lerp(colour.xyz, max(colour.xyz, shine * clamp(1.0 / most, 1.0, abs(glowing))), share);
    const float opacity = saturate(colour.w);
    colour.w = isSolid ? colour.w * kSolidBloom : opacity + opacity * (1.0 - opacity) * kSeeThroughOpacity;
#endif
    return colour;
}

float4 main(PixelInput input
#ifdef ALPHA_TEST
            , out uint coverage : SV_Coverage
#endif
            ) : SV_Target0
{
    const MaterialHeader material = ReadMaterial();
    ReadInputs(input);
    ReadPlainTextures(material);
    [branch]
    if (material.drop >> 8)
    {
        if (RunLayers(material.drop).x >= 0.0)
            discard;
    }
    [branch]
    if (material.view != kNoIndex)
        ReadParallaxTextures(material);
    if (material.recolourMask != kNoIndex)
        Recolour(sources[material.recolourMask].xy);
    if (material.position != kNoIndex)
        toEye = SafeNormalize(eye - inputs[material.position].xyz);
    sources[kFirstSource + kSourceToEye] = float4(toEye, 0.0);
    FindNormal(material);
    ReadDirectedTextures(material);

    [branch]
    if (material.lit)
        FindLight(material, input.position.xy);

    tinted = Switch(129);
    EACH_PART(material.partCount, AddPart)
    float4 colour = surface;
    if (material.gleams)
        colour.w += lighting.sunGleam;
    [branch]
    if (glowing != 0.0)
        colour = Shining(colour);

    if (material.overlaid && Switch(132))
        colour = Overlaid(colour, sources[material.readCount - 1]);
    if (material.greys)
        colour.xyz = Grey(colour.xyz);
    if (material.exposed)
        colour = Expose(colour);
#ifdef ALPHA_TEST
    colour = TestedSmoothly(colour, coverage);
#endif
    return colour;
}
