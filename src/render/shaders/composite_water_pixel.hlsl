#include "pixel.hlsli"
#include "water_common.hlsli"

// The level's sheet of water: what's under it, the reflection, the sky and two lights, on a swell with small waves.

Texture2DArray<float4> swellVolume : register(t0); // the height in z, and how much foam there is in y
Texture2D<float4> skyColours : register(t2);       // by how far up it is
Texture2D<float4> foam : register(t3);
Texture2D<float4> waveMap : register(t4);          // green: the swell's phase
Texture2D<float4> holeMask : register(t5);
Texture2D<float4> reflection : register(t6);
Texture2D<float4> scene : register(t7);
Texture2D<float4> sceneDepth : register(t8);
Texture2DArray<float4> swellNormals : register(t9);
Texture2DArray<float4> currentWaves : register(t10);
Texture2D<float4> simulatedNormals : register(t16);
SamplerState swellSampler_linear_miplinear_volumelinear_aniso4 : register(s0);
SamplerState detailSampler_linear_miplinear_volumelinear_aniso4_t9 : register(s1);
SamplerState skySampler_linear_miplinear : register(s2);
SamplerState foamSampler_linear_miplinear : register(s3);
SamplerState waveSampler_linear_miplinear : register(s4);
SamplerState holeSampler_linear_miplinear : register(s5);
SamplerState reflectionSampler_linear_miplinear : register(s6);
SamplerState sceneSampler_point : register(s7);
SamplerState sceneDepthSampler_point : register(s8);
SamplerState normalSampler_linear_miplinear_volumelinear_aniso2 : register(s9);
SamplerState currentSampler_linear_miplinear_volumelinear : register(s10);
SamplerState simulatedSampler_linear_t16 : register(s11);

static const float4x4 kToClip = float4x4(c[8], c[9], c[10], c[11]);
static float4 toViewZ = c[14];
static float4 toViewW = c[15];
static float4 screenParts = c[222]; // not zero: the upper half, the lower half, one of four tiles, all of it
static float currentLevel = c[227].y;
static float currentReach = c[227].z;
static float currentStrength = c[227].w;
static float2 currentCentre = c[228].xy;
static float currentPerDistance = c[228].z;
static float currentFrame = c[228].w;
static float3 waterColour = c[232].xyz;
static float3 swellColour = c[233].xyz; // added where the swell is high
static float shorePerDepth = c[234].z;
static float shoreClearness = c[234].w;
static float foamScale = c[240].x;
static float foamSpeed = c[240].y;
static float skyStrength = c[240].z;
static float swellPhaseSpread = c[241].x;
static float leastBehind = c[241].y;
static float leastReflection = c[242].x;
static float mostReflection = c[242].y;
static float reflectionStrength = c[242].z;
static float shading = c[242].w;
static float4 lightColour = c[243]; // and the foam's strength
static float4 secondLightColour = c[244]; // and how much light makes the water opaque
static float lightPower = c[245].x;
static float secondLightPower = c[245].y;
static float murk = c[245].z;
static float distortion = c[245].w;
static float3 secondLightDirection = c[246].xyz;
static float3 lightDirection = c[247].xyz;
static float detailPhase = c[248].x;
static float swellPhase = c[248].y;
static float detailScale = c[248].z;
static float swellScale = c[248].w;
static float2 depthToView = c[249].zw;
static float time = c[253].y;
static float3 eye = c[254].xyz;
static float4 simulatedBounds = c[255]; // the least and greatest u, then v

static const bool kIsUpperHalf = Switch(128);
static const bool kHasSimulation = Switch(129);
static const bool kHasHoles = Switch(130);
static const bool kHasCurrent = Switch(131);
static const bool kHasFoam = Switch(132);
static const bool kHasTwoCameras = Switch(134);

static const float kHalf = 8.0 / 15.0; // of the picture's height, with the few lines that both halves have
static const float kMurkPerDistance = 0.012;

// ---- The surface's normals.

// The normal of the water around the player's vehicle, which fades out to the simulation's edges.
float3 WithSimulation(float3 normal, float2 onSheet)
{
    const float2 place = (onSheet - simulatedBounds.xz) / (simulatedBounds.yw - simulatedBounds.xz);
    const float2 sides = Arranged(simulatedNormals.Sample(simulatedSampler_linear_t16, place), 16).xy * 2.0 - 1.0;
    const float3 simulated = Normalized(float3(sides.x, 1.0 - dot(sides, sides), sides.y));
    normal.xz += simulated.xz * saturate(5.0 - 5.0 * length(place * 2.0 - 1.0));
    return normalize(normal);
}

// Turns the normal the way that the current's waves lean. The game's own turn, whose cross product has a wrong sign.
float3 WithCurrent(float3 normal, float2 place)
{
    const float2 from = place - currentCentre;
    const float away = length(from);
    const float amount = saturate(currentReach - away) * currentStrength;
    const float at = saturate(away * currentPerDistance);
    const float4 wave = SampleStackLevel(currentWaves, currentSampler_linear_miplinear_volumelinear,
                                         float3(at, at, currentFrame), currentLevel, 10);
    const float2 slope = normalize(from) * (wave.z * 2.0 - 1.0039216);
    float3 up = normalize(float3(slope * amount, sqrt(abs(1.0 - dot(slope, slope)))));
    const float2 steeper = up.xy * up.z;
    up = normalize(float3(steeper * amount, sqrt(abs(1.0 - dot(steeper, steeper)))));

    const float3 axis = Normalized(float3(up.y, 0.0, -up.x));
    const float3 side = Normalized(cross(normal, axis) * float3(1.0, -1.0, 1.0));
    return side * dot(up.xy, up.xy) + axis * dot(normal, axis) * (1.0 - up.z) + normal * up.z;
}

// The small waves' normal on the large ones'.
float3 WithDetail(float3 normal, float2 place)
{
    const float3 at = float3(place * detailScale, detailPhase);
    const float3 detail = UnpackNormal(
        SampleStack(swellNormals, detailSampler_linear_miplinear_volumelinear_aniso4_t9, at, 9).xy);
    const float3 across = Normalized(float3(0.0, normal.z, -normal.y));
    const float3 along = Normalized(float3(normal.z * normal.z - normal.y * normal.y, normal.x * normal.y, 0.0));
    return Normalized(normal * detail.y - across * detail.x + along * detail.z);
}

struct Surface
{
    float4 position;
    float3 normal;
    float3 detailed; // with the small waves
    float2 swellPlace;
    float height;
    float foam;
};

float3 SwellPlace(PixelInput input)
{
    const float phase = Arranged(waveMap.Sample(waveSampler_linear_miplinear, input.texcoord1.xy), 4).y;
    return float3(input.texcoord0.xz * swellScale, phase * swellPhaseSpread + swellPhase);
}

Surface SurfaceAt(PixelInput input, bool hasCurrent)
{
    const float3 at = SwellPlace(input);
    const float4 swell = SampleStack(swellVolume, swellSampler_linear_miplinear_volumelinear_aniso4, at, 0);
    Surface surface;
    surface.position = input.texcoord0;
    surface.swellPlace = at.xy;
    surface.height = swell.z;
    surface.foam = swell.y;
    surface.normal = UnpackNormal(
        SampleStack(swellNormals, normalSampler_linear_miplinear_volumelinear_aniso2, at, 9).xy);
    if (kHasSimulation)
        surface.normal = WithSimulation(surface.normal, input.texcoord1.xy);
    if (hasCurrent)
        surface.normal = WithCurrent(surface.normal, input.texcoord0.xz);
    surface.detailed = WithDetail(surface.normal, input.texcoord0.xz);
    return surface;
}

// ---- What's behind it.

float2 OnScreen(float4 position)
{
    const float4 clip = mul(kToClip, position);
    return float2(0.5, -0.5) * clip.xy / clip.w + 0.5;
}

float DepthAt(float2 place)
{
    return Arranged(sceneDepth.Sample(sceneDepthSampler_point, place), 8).x;
}

// The distance along the view that a depth is.
float Distance(float depth)
{
    const float divisor = depth + depthToView.x;
    return divisor != 0.0 ? -depthToView.y / divisor : 0.0;
}

float ViewZ(float4 position)
{
    return dot(position, toViewZ) / dot(position, toViewW);
}

// How far the small waves move what's seen, less where little is behind them.
float2 Moved(Surface surface, float behind)
{
    return surface.detailed.xz * distortion * saturate(behind);
}

// Keeps a place in its part of the picture by mirroring it at the part's edges.
float Mirrored(float at, float least, float greatest)
{
    return 2.0 * clamp(at, least, greatest) - at;
}

float MirroredInParts(float at)
{
    if (screenParts.w != 0.0)
        at = Mirrored(at, 0.0, 1.0);
    if (screenParts.x != 0.0)
        at = Mirrored(at, 0.0, kHalf);
    if (screenParts.y != 0.0)
        at = Mirrored(at, kHalf, 1.0);
    if (screenParts.z == 1.0)
        at = Mirrored(at, 0.0, 16.0 / 15.0);
    if (screenParts.z == 3.0)
        at = Mirrored(at, 0.0, 1.0 / 11.0);
    if (screenParts.z == 4.0)
        at = saturate(at - 1.0 / 11.0) * 2.05 + 2.0 / 11.0 - at;
    return at;
}

float ClearnessAt(float behind)
{
    static const float kMostClear = 0.7;
    return min(saturate(exp2(-abs(behind * murk))), kMostClear);
}

// ---- The colour.

float3 LightsIn(float3 mirrored)
{
    return Power(saturate(dot(mirrored, -lightDirection)), lightPower) * lightColour.xyz +
           Power(saturate(dot(mirrored, -secondLightDirection)), secondLightPower) * secondLightColour.xyz;
}

float ShadeOn(float3 direction)
{
    return lerp(1.0, saturate(dot(direction, -lightDirection)), shading);
}

float3 SkyIn(float3 mirrored)
{
    const float up = abs(mirrored.y) * 0.5 + 0.5;
    return Arranged(skyColours.Sample(skySampler_linear_miplinear, up.xx), 2).xyz * skyStrength;
}

// How much the water reflects, the most where it's looked at along it.
float ReflectedShare(float3 look)
{
    const float along = 1.0 - abs(look.y);
    const float share = saturate(reflectionStrength * along * along * along * along);
    return max(min(share, mostReflection), leastReflection);
}

float3 WaterColour(Surface surface)
{
    return surface.height * swellColour + waterColour;
}

float3 FoamColour(Surface surface)
{
    const float2 place = surface.swellPlace * foamScale + foamSpeed * time;
    return Arranged(foam.Sample(foamSampler_linear_miplinear, place), 3).xyz * surface.foam * lightColour.w;
}

float4 Composed(float3 water, float3 behind, float clearness, float3 lights)
{
    return Tested(float4(lerp(water, behind, clearness) + lights, secondLightColour.w * lights.x));
}

float4 WaterSheet(PixelInput input) : SV_Target0
{
    if (kHasHoles)
    {
        const float hole = Arranged(holeMask.Sample(holeSampler_linear_miplinear, input.texcoord1.xy), 5).z;
        if (hole != 0.0)
            discard;
    }
    const Surface surface = SurfaceAt(input, kHasCurrent);
    const float3 look = Normalized(surface.position.xyz - eye);
    const float3 mirrored = reflect(look, surface.normal);
    float3 mirroredByDetail = reflect(look, surface.detailed);

    // The game adds the reflected direction's z here instead of the surface's in the view.
    const float2 screen = OnScreen(surface.position);
    const float straight = abs(Distance(DepthAt(screen)) + mirroredByDetail.z) * kMurkPerDistance;
    const float2 aside = screen + Moved(surface, straight);
    float2 moved = aside;
    // It also leaves how far that moves the place in the direction's y, so that the lights are at the horizon.
    if (screenParts.w != 0.0)
    {
        moved.y = Mirrored(aside.y, 0.0, 1.0);
        mirroredByDetail.y = -abs(moved.y - aside.y);
    }
    else
    {
        moved.y = kIsUpperHalf ? Mirrored(aside.y, 0.0, kHalf) : Mirrored(aside.y, kHalf, 1.0);
        mirroredByDetail.y = kIsUpperHalf ? aside.y - moved.y : moved.y - aside.y;
    }
    const float3 lights = LightsIn(mirroredByDetail);
    const float3 reflected = Arranged(reflection.Sample(reflectionSampler_linear_miplinear, moved), 6).xyz;

    // The position's w stands where the depth at the moved place would be.
    float behind = (Distance(surface.position.w) + ViewZ(surface.position)) * kMurkPerDistance;
    if (behind - straight < leastBehind)
    {
        behind = straight;
        moved = screen;
    }
    const float3 seen = Arranged(scene.Sample(sceneSampler_point, moved), 7).xyz;

    float3 water = lerp(WaterColour(surface), reflected, ReflectedShare(look)) + SkyIn(mirrored);
    if (kHasFoam)
        water += FoamColour(surface);
    return Composed(water * ShadeOn(mirrored), seen, ClearnessAt(behind), lights);
}

// For pictures of up to four parts, with clearer water at the shore.
float4 WaterSheetWithShore(PixelInput input) : SV_Target0
{
    const Surface surface = SurfaceAt(input, false);
    const float3 look = Normalized(surface.position.xyz - eye);

    const float2 screen = OnScreen(surface.position);
    const float depthBehind = abs(Distance(DepthAt(screen)) + dot(surface.position, toViewZ));
    const float straight = depthBehind * kMurkPerDistance;
    const float2 moved = screen + Moved(surface, straight);
    const float2 inPart = float2(moved.x, MirroredInParts(moved.y));
    const float3 seen = Arranged(scene.Sample(sceneSampler_point, inPart), 7).xyz;
    float behind = (Distance(DepthAt(inPart)) + ViewZ(surface.position)) * kMurkPerDistance;
    if (behind - straight < leastBehind)
        behind = straight;

    float3 water = WaterColour(surface);
    if (!kHasTwoCameras)
    {
        const float3 reflected = Arranged(reflection.Sample(reflectionSampler_linear_miplinear, moved), 6).xyz;
        water = lerp(water, reflected, ReflectedShare(look));
    }
    water += SkyIn(reflect(look, surface.normal)) + FoamColour(surface);

    const float shore = 1.0 - saturate((log2(depthBehind + 1.0) + 1.0) * shorePerDepth);
    const float clearness = saturate(ClearnessAt(behind) + shore * shore * shoreClearness);
    return Composed(water * ShadeOn(surface.normal), seen, clearness, LightsIn(reflect(look, surface.detailed)));
}
