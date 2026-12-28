#include "water_grid.hlsli"
#include "water_patches.hlsli"

// Simulated water, finely around the middle and coarsely everywhere else, and the land that it runs over.

static const uint kViewRow = 32;
static const uint kProjectionRow = 36;
static const float kLeastDepth = 0.00024414;
static const float kNoiseScale = 0.02;
static const float kLandDepthScale = 0.0025;

static float upwards = c[40].x; // of a normal before it's made as long as 1
static float4 mapOffsets = c[62];
static float opacityByHeight = c[60].z;
static float3 noiseOffset = c[193].xyz;

// Fine water.
static float coarseUpwards = c[40].y;
static float2 velocityRange = c[61].xy; // a scale and an offset
static float2 foamBySpeed = c[65].zw;   // likewise
static float2 fineMiddle = c[194].xz;

// Coarse water.
static float4 fineArea = c[64]; // where the fine water is drawn instead
static float noiseStrength = c[65].y;
static float firstPatch = c[192].x;

// Land.
static float groundRepeat = c[40].y;
static float2 layerByHeight = c[40].zw; // a scale and an offset

Texture2D<float4> velocities : register(t1);
Texture2D<float4> coarseHeights : register(t5);
Texture2D<float4> colours : register(t6);
Texture2D<float4> heights : register(t16);
Texture2D<float4> groundHeights : register(t17);
Texture2D<float4> firstFlow : register(t18);
Texture2D<float4> waterHeights : register(t18);
Texture2D<float4> secondFlow : register(t19);
SamplerState heightSampler_linear_t16 : register(s0);
SamplerState velocitySampler_linear : register(s1);
SamplerState groundSampler_linear_t17 : register(s2);
SamplerState groundSampler_t17 : register(s2);
SamplerState flowSampler_linear_t18 : register(s3);
SamplerState secondFlowSampler_linear_t19 : register(s4);
SamplerState coarseSampler_linear : register(s5);
SamplerState colourSampler_linear : register(s6);

float2 PlaceOnGrid(QuadInput input, float number)
{
    // The tessellator only has corners 0 to 3; what the game's shader does with others is kept.
    const float2 swapped = float2(1.0 - input.numberAndPlace.y, input.numberAndPlace.y);
    return CellAt(number) + (input.corner <= 3.0 ? PlaceInQuad(input) : swapped);
}

float3 NormalInView(float2 slopes, float up)
{
    return Normalized(mul((float3x3)Rows3(kViewRow), float3(slopes.x, up, slopes.y)));
}

float4 Projected(float3 inView)
{
    return mul(Rows4(kProjectionRow), float4(inView, 1.0));
}

// How much the fine simulation counts, less and less towards its edges.
float FineShare(float2 place)
{
    const float2 fromMiddle = place * 2.0 - 1.0;
    const float2 fromFine = fromMiddle - fineMiddle;
    const float edge = saturate(dot(fromMiddle, fromMiddle));
    return saturate(1.0 - dot(fromFine, fromFine)) * saturate(1.0 - edge * edge * edge * edge);
}

float3 CoarseHeightsAt(float2 place)
{
    float2 size;
    coarseHeights.GetDimensions(size.x, size.y);
    return float3(HeightAt(coarseHeights, coarseSampler_linear, 5, place),
                  HeightAt(coarseHeights, coarseSampler_linear, 5, place + float2(0.5, 0.0) / size),
                  HeightAt(coarseHeights, coarseSampler_linear, 5, place + float2(0.0, 0.5) / size));
}

PatchOutput FineWater(QuadInput input)
{
    PatchOutput output = (PatchOutput)0;
    const float2 onGrid = PlaceOnGrid(input, input.numberAndPlace.x);
    const float2 ground = OnGround(onGrid);
    const float4 places = onGrid.xyxy * gridToTexture + mapOffsets; // on the fine maps, then on the coarse ones

    const float share = FineShare(places.xy);
    const float3 around = lerp(CoarseHeightsAt(places.zw), HeightsAt(heights, heightSampler_linear_t16, 16, places.xy),
                               share);
    const float depth = around.x - HeightAt(groundHeights, groundSampler_linear_t17, 17, places.zw);
    const float2 velocity = Arranged(velocities.SampleLevel(velocitySampler_linear, places.xy, 0.0), 1).xy *
                                velocityRange.x + velocityRange.y;

    const float2 slopes = (around.x - around.yz) * heightToWorld.x;
    const float3 world = float3(ground.x, InWorld(around.x), ground.y);
    const float3 inView = mul(Rows3(kViewRow), float4(world, 1.0));
    Place(output.vertex, Projected(inView));

    output.vertex.texcoord0.xy = Arranged(firstFlow.SampleLevel(flowSampler_linear_t18, places.xy, 0.0), 18).xy;
    output.vertex.texcoord0.zw = Arranged(secondFlow.SampleLevel(secondFlowSampler_linear_t19, places.xy, 0.0), 19).xy;
    output.vertex.texcoord1.xyz = NormalInView(slopes, lerp(coarseUpwards, upwards, share));
    output.vertex.texcoord1.w = saturate(length(velocity) * foamBySpeed.x + foamBySpeed.y);
    output.vertex.texcoord2 = float4(inView, share);
    output.vertex.texcoord3.xyz = float3(ground * kNoiseScale + noiseOffset.xy, frac(noiseOffset.z));
    output.vertex.texcoord3.w = saturate(depth * 0.5 * heightToWorld.x);
    output.vertex.colour0.xyz = Arranged(colours.SampleLevel(colourSampler_linear, places.zw, 0.0), 6).xyz;
    output.cullDistance = depth <= kLeastDepth ? kCulled : 1.0;
    return output;
}

PatchOutput CoarseWater(QuadInput input)
{
    PatchOutput output = (PatchOutput)0;
    const float2 onGrid = PlaceOnGrid(input, input.numberAndPlace.x + firstPatch);
    const float2 ground = OnGround(onGrid);
    const float4 places = onGrid.xyxy * gridToTexture + mapOffsets;

    const float3 around = HeightsAt(heights, heightSampler_linear_t16, 16, places.zw);
    const float depth = around.x - HeightAt(groundHeights, groundSampler_linear_t17, 17, places.zw);
    const bool isFine = all(places.xy >= fineArea.xy) && all(places.xy <= fineArea.zw);

    const float2 slopes = (around.x - around.yz) * heightToWorld.x;
    const float3 world = float3(ground.x, InWorld(around.x), ground.y);
    const float3 inView = mul(Rows3(kViewRow), float4(world, 1.0));
    Place(output.vertex, Projected(inView));

    output.vertex.texcoord0.xyz = float3(ground * kNoiseScale + noiseOffset.xy, frac(noiseOffset.z));
    output.vertex.texcoord1.xyz = NormalInView(slopes, upwards);
    output.vertex.texcoord1.w = saturate(depth * heightToWorld.x * 0.5) * noiseStrength;
    output.vertex.texcoord2 = float4(inView, saturate(around.x * opacityByHeight));
    output.vertex.colour0.xyz = Arranged(colours.SampleLevel(colourSampler_linear, places.zw, 0.0), 6).xyz;
    output.cullDistance = depth <= kLeastDepth || isFine ? kCulled : 1.0;
    return output;
}

float3 LandNormal(float2 slopes)
{
    return mul((float3x3)Rows3(kViewRow), Normalized(float3(slopes.x, upwards, slopes.y)));
}

struct Ground
{
    float2 place;
    float3 world;
    float2 slopes;
};

Ground GroundAt(QuadInput input)
{
    Ground ground;
    const float2 onGrid = PlaceOnGrid(input, input.numberAndPlace.x);
    ground.place = onGrid * gridToTexture.xy + gridToTexture.zw;
    const float3 around = HeightsAt(heights, heightSampler_linear_t16, 16, ground.place);
    ground.world.xz = OnGround(onGrid);
    ground.world.y = InWorld(around.x);
    ground.slopes = (around.x - around.yz) * heightToWorld.x;
    return ground;
}

// The base is the height that the ground has been piled up on.
VertexOutput Land(Ground ground, float base)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, mul(Rows4(kProjectionRow), mul(Rows4(kViewRow), float4(ground.world, 1.0))));
    output.texcoord0.xy = ground.place * groundRepeat;
    output.texcoord0.z = saturate(ground.world.y * layerByHeight.x + layerByHeight.y);
    output.texcoord0.w = saturate((ground.world.y - InWorld(base)) * kLandDepthScale);
    output.texcoord1.xyz = LandNormal(ground.slopes);
    return output;
}

VertexOutput LandWithoutWater(QuadInput input)
{
    const Ground ground = GroundAt(input);
    return Land(ground, HeightAt(groundHeights, groundSampler_linear_t17, 17, ground.place));
}

VertexOutput LandUnderWater(QuadInput input)
{
    const Ground ground = GroundAt(input);
    VertexOutput output = Land(ground, HeightAt(groundHeights, groundSampler_t17, 17, ground.place));
    const float3 water = HeightsAt(waterHeights, flowSampler_linear_t18, 18, ground.place);
    output.texcoord2.x = dot(c[48], float4(ground.world, 1.0)); // on the shadow map
    output.texcoord2.y = dot(c[49], float4(ground.world, 1.0));
    output.texcoord3.xyz = LandNormal((water.x - water.yz) * heightToWorld.x);
    output.texcoord3.w = (InWorld(water.x) - ground.world.y) * kLandDepthScale;
    return output;
}
