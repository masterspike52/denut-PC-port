#ifndef DENUT_MATERIAL_HLSLI
#define DENUT_MATERIAL_HLSLI

#include "model_constants.hlsli"

// render::MaterialConstants in src/render/material.h, which says what everything here is.
static const uint kMaterialParts = 8;
static const uint kMaterialReads = 10;
static const uint kMaterialLayers = 24;
static const uint kNoIndex = 0xFF;

static const uint kSourceTexture = 1;
static const uint kSourceVertexColour = 2;
static const uint kSourceToEye = 3;
static const uint kSourceNormal = 4;
static const uint kSourceRecolour = 5;

static const uint kSet = 0;
static const uint kMultiply = 1;
static const uint kBlend = 2;

static const uint kLightNone = 0;
static const uint kLightDiffuse = 1;
static const uint kLightHighlight = 2;
static const uint kLightGlow = 3;
static const uint kLightOpacity = 4;
static const uint kLightSunlight = 5;

static const uint kReadPlain = 0;
static const uint kReadVolume = 1;
static const uint kReadParallax = 2;
static const uint kReadMirror = 3;
static const uint kReadCube = 4;
static const uint kReadFacing = 5;
static const uint kReadOverlay = 6;

static const uint kDirectionNormal = 0;
static const uint kDirectionToEye = 1;
static const uint kDirectionLongNormal = 2;
static const uint kDirectionBumps = 3;
static const uint kDirectionInput = 4;
static const uint kDirectionNormalizedInput = 5;

static const uint kLeftoverHues = 1;

static const uint kTintColours = 1;
static const uint kTintRemoves = 2;
static const uint kTintAdds = 3;

struct MaterialLayer
{
    float3 termScale;
    uint term;
    float3 termOffset;
    uint mask;
    float3 maskScale;
    uint operation;
    float3 maskOffset;
    uint unused;
};

cbuffer Material : register(b2)
{
    uint4 materialHeader[3 + kMaterialParts / 4]; // the flags, the inputs, the runs, then the parts
    uint4 materialReads[kMaterialReads * 2];
    MaterialLayer materialLayers[kMaterialLayers];
};

// tools/materials gives a render::MaterialStructure as these four, so that what follows from it is worked out in advance.
// Vulkan's compiler only does that for an array once it knows how often the loops go that read it.
#ifdef MATERIAL_HEADER
#define MATERIAL_LOOP [unroll]
// Do with each number below count. Vulkan's compiler doesn't unroll a loop that has another in it, so they're written out.
#define DO_ONE(count, Do, i) if (i < count) Do(i);
#define EACH_PART(count, Do) DO_ONE(count, Do, 0) DO_ONE(count, Do, 1) DO_ONE(count, Do, 2) DO_ONE(count, Do, 3) \
    DO_ONE(count, Do, 4) DO_ONE(count, Do, 5) DO_ONE(count, Do, 6) DO_ONE(count, Do, 7)
#define EACH_READ(count, Do) EACH_PART(count, Do) DO_ONE(count, Do, 8) DO_ONE(count, Do, 9)
static const uint headerWords[12] = {MATERIAL_HEADER};
static const uint partWords[kMaterialParts] = {MATERIAL_PARTS};
static const uint readWords[kMaterialReads * 5] = {MATERIAL_READS};
static const uint layerWords[kMaterialLayers * 3] = {MATERIAL_LAYERS};

uint4 HeaderAt(uint row)
{
    const uint at = row * 4;
    return uint4(headerWords[at], headerWords[at + 1], headerWords[at + 2], headerWords[at + 3]);
}

uint PartWordAt(uint index)
{
    return partWords[index];
}

uint4 ReadWordsAt(uint index)
{
    const uint at = index * 5;
    return uint4(readWords[at], readWords[at + 1], readWords[at + 2], readWords[at + 3]);
}

float FacingScaleAt(uint index)
{
    return asfloat(readWords[index * 5 + 4]);
}

MaterialLayer LayerAt(uint index)
{
    const uint at = index * 3;
    MaterialLayer layer = materialLayers[index];
    layer.term = layerWords[at];
    layer.mask = layerWords[at + 1];
    layer.operation = layerWords[at + 2];
    return layer;
}
#else
#define MATERIAL_LOOP [loop]
#define EACH_PART(count, Do) [loop] for (uint each = 0; each < count; ++each) Do(each);
#define EACH_READ(count, Do) EACH_PART(count, Do)

uint4 HeaderAt(uint row)
{
    return materialHeader[row];
}

uint PartWordAt(uint index)
{
    return materialHeader[3 + index / 4][index % 4];
}

uint4 ReadWordsAt(uint index)
{
    return materialReads[index * 2];
}

float FacingScaleAt(uint index)
{
    return asfloat(materialReads[index * 2 + 1].x);
}

MaterialLayer LayerAt(uint index)
{
    return materialLayers[index];
}
#endif

uint Byte(uint word, uint index)
{
    return word >> (index * 8) & 0xFF;
}

struct MaterialHeader
{
    bool lit;
    bool shadowed;
    uint biases;
    bool exposed;
    bool greys;
    bool overlaid;
    bool nearLit;
    bool gleams;
    uint readCount;
    uint partCount;
    uint recolourMask;
    uint gloss;
    uint position;
    uint normal;
    uint view;
    uint3 rows;
    float roughnessPower;
    uint bumps; // each a run of layers: the first and how many
    uint slopes;
    uint drop;
};

MaterialHeader ReadMaterial()
{
    const uint4 flags = HeaderAt(0);
    const uint4 places = HeaderAt(1);
    const uint4 runs = HeaderAt(2);
    MaterialHeader m;
    m.lit = Byte(flags.x, 0);
    m.shadowed = Byte(flags.x, 1);
    m.biases = Byte(flags.x, 2);
    m.exposed = Byte(flags.y, 0);
    m.greys = Byte(flags.y, 1);
    m.overlaid = Byte(flags.y, 2);
    m.nearLit = Byte(flags.y, 3);
    m.gleams = Byte(flags.z, 0);
    m.readCount = Byte(flags.z, 2);
    m.partCount = Byte(flags.z, 3);
    m.recolourMask = Byte(flags.w, 0);
    m.gloss = Byte(flags.w, 1);
    m.position = Byte(places.x, 0);
    m.normal = Byte(places.x, 1);
    m.view = Byte(places.x, 2);
    m.rows = uint3(Byte(places.y, 0), Byte(places.y, 1), Byte(places.y, 2));
    m.roughnessPower = asfloat(places.z);
    m.bumps = runs.x & 0xFFFF;
    m.slopes = runs.x >> 16;
    m.drop = runs.y & 0xFFFF;
    return m;
}

struct MaterialPart
{
    uint light;
    uint tint;
    uint layers;
};

MaterialPart PartAt(uint index)
{
    const uint word = PartWordAt(index);
    MaterialPart part;
    part.light = Byte(word, 0);
    part.tint = Byte(word, 1);
    part.layers = word >> 16;
    return part;
}

struct MaterialRead
{
    uint kind;
    uint input;
    uint2 components;
    bool saturated;
    bool flat;
    uint leftover;
    uint axisDepth;
    uint2 directions;
    uint2 directionInputs;
    uint axis;
    uint values;
    uint paint;
    float facingScale;
};

uint ReadKindAt(uint index)
{
    return Byte(ReadWordsAt(index).x, 1);
}

MaterialRead ReadAt(uint index)
{
    const uint4 words = ReadWordsAt(index);
    MaterialRead read;
    read.kind = Byte(words.x, 1);
    read.input = Byte(words.x, 2);
    read.components = uint2(words.x >> 24 & 3, words.x >> 26 & 3);
    read.saturated = Byte(words.y, 0);
    read.flat = Byte(words.y, 1);
    read.leftover = Byte(words.y, 2);
    read.axisDepth = Byte(words.y, 3);
    read.directions = uint2(Byte(words.z, 0), Byte(words.z, 1));
    read.directionInputs = uint2(Byte(words.z, 2), Byte(words.z, 3));
    read.axis = words.w & 0xFFFF;
    read.values = Byte(words.w, 2);
    read.paint = Byte(words.w, 3);
    read.facingScale = FacingScaleAt(index);
    return read;
}

// What the layers are made of, as far as the shader has worked it out: the reads' values, then the vertices' colour, the
// eye's direction, the normal and the slot's colour, in the order of render::MaterialSource.
static const uint kFirstSource = kMaterialReads - kSourceVertexColour;
static float4 sources[kMaterialReads + 4];

float3 LayerTerm(uint term, float3 scale, float3 offset)
{
    const uint source = Byte(term, 0);
    const uint swizzle = Byte(term, 2);
    const float4 from = sources[source <= kSourceTexture ? Byte(term, 1) : kFirstSource + source];
    float3 value = offset;
    if (source != 0)
        value += float3(from[swizzle & 3], from[swizzle >> 2 & 3], from[swizzle >> 4 & 3]) * scale;
    return Byte(term, 3) ? saturate(value) : value;
}

float3 RunLayers(uint run)
{
    float3 colour = 0.0;
    const uint end = (run & 0xFF) + (run >> 8);
    MATERIAL_LOOP
    for (uint i = run & 0xFF; i < end; ++i)
    {
        const MaterialLayer layer = LayerAt(i);
        const uint operation = Byte(layer.operation, 0);
        const float3 term = LayerTerm(layer.term, layer.termScale, layer.termOffset);
        float3 mask = 1.0;
        [branch]
        if (Byte(layer.operation, 1))
            mask = LayerTerm(layer.mask, layer.maskScale, layer.maskOffset);
        if (operation == kSet)
            colour = term;
        else if (operation == kMultiply)
            colour *= 1.0 + (term - 1.0) * mask;
        else if (operation == kBlend)
            colour += (term - colour) * mask;
        else
            colour += term * mask;
    }
    return colour;
}

#endif
