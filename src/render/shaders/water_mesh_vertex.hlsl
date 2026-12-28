#include "vertex.hlsli"

// Simulated water and liquid drawn with a mesh, whose vertices get their heights from a texture.

static const uint kViewRow = 32;
static const uint kProjectionRow = 36;
static const uint kClipBeforeRow = 42; // where everything was on the screen a frame ago
static const float kNearer = 0.01;     // so that it wins against the ground it lies on

static float upwards = c[40].x; // of a normal before it's made as long as 1
static float2 slopeToSpeed = c[46].yx;
static float2 heightToWorld = c[48].xy;

Texture2D<float4> heights : register(t16);
Texture2D<float4> groundHeights : register(t17);
SamplerState heightSampler_t16 : register(s0);
SamplerState groundSampler_t17 : register(s1);

struct MeshInput
{
    float3 position : POSITION0; // the height isn't used
    float2 coordinates : TEXCOORD0;
};

struct MeshOutput
{
    VertexOutput vertex;
    float cullDistance : CULL_DISTANCE;
};

struct Surface
{
    float3 world;
    float2 slopes;
    float4 inView;
    float4 clip;
    float3 normal; // in view space
    bool isDry;
};

Surface SurfaceAt(MeshInput input, float2 range)
{
    Surface surface;
    const float2 place = input.coordinates;
    const float height = Arranged(heights.SampleLevel(heightSampler_t16, place, 0.0), 16).x * range.x + range.y;
    const float2 next = float2(Arranged(heights.SampleLevel(heightSampler_t16, place, 0.0, int2(1, 0)), 16).x,
                               Arranged(heights.SampleLevel(heightSampler_t16, place, 0.0, int2(0, 1)), 16).x) *
                            range.x + range.y;
    const float ground = Arranged(groundHeights.SampleLevel(groundSampler_t17, place, 0.0), 17).x * range.x + range.y;
    surface.world = float3(input.position.x, height, input.position.z);
    surface.slopes = height - next;
    surface.inView = mul(Rows4(kViewRow), float4(surface.world, 1.0));
    surface.clip = mul(Rows4(kProjectionRow), surface.inView);
    surface.normal = mul((float3x3)Rows3(kViewRow), Normalized(float3(surface.slopes.x, upwards, surface.slopes.y)));
    surface.isDry = height == ground;
    return surface;
}

void PlaceNearer(inout VertexOutput output, float4 clip)
{
    Place(output, float4(clip.xy, clip.z - kNearer, clip.w));
}

MeshOutput Water(MeshInput input)
{
    MeshOutput output = (MeshOutput)0;
    const Surface surface = SurfaceAt(input, float2(1.0, 0.0));
    PlaceNearer(output.vertex, surface.clip);
    output.vertex.texcoord0 = ToPicture(surface.clip);
    output.vertex.texcoord1.xyz = surface.normal;
    output.vertex.texcoord2.xyz = surface.inView.xyz;
    output.cullDistance = surface.isDry ? kCulled : 1.0;
    return output;
}

MeshOutput Liquid(MeshInput input)
{
    MeshOutput output = (MeshOutput)0;
    const Surface surface = SurfaceAt(input, heightToWorld);
    PlaceNearer(output.vertex, surface.clip);
    output.vertex.texcoord0 = float4(input.coordinates, surface.inView.z, 0.0);
    output.vertex.texcoord1 = ToPicture(surface.clip);
    output.vertex.texcoord2 = mul(Rows4(kClipBeforeRow), float4(surface.world, 1.0));
    output.vertex.texcoord3.xyz = surface.normal;
    output.vertex.texcoord4.xy = surface.slopes * slopeToSpeed;
    output.cullDistance = surface.isDry ? kCulled : 1.0;
    return output;
}
