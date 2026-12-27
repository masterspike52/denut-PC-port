#include "pixel.hlsli"
#include "water_common.hlsli"

// The surface of the levels' water: two layers of waves, ripples and foam at the shore, and what's behind and above it.

static const uint kClipRow = 8;
static const uint kViewRow = 12;
static const float kPerDistance = 0.012; // from the distance behind the surface to how much it hides
static const float kRipplesToShore = 4.77;
static const float kUpperPart = 0.53333333; // how much of the screen is drawn first

static float4 screenPart = c[222]; // which part of the screen is being drawn, and in z that of one player's half
static float rippleSpeed = c[231].x; // for a volume of ripples it's the frame
static float3 darkColour = c[232].xyz;
static float3 ownColour = c[233].xyz;
static float shallowFalloff = c[234].z;
static float shallowClearness = c[234].w;
static float4 shoreColour = c[239]; // and what the wave's height adds to it
static float foamScale = c[240].x;
static float foamSpeed = c[240].y;
static float skyStrength = c[240].z;
static float closePhaseSpread = c[241].x;
static float leastBehind = c[241].y; // the least distance behind the surface for something seen through it
static float2 mirrorRange = c[242].xy;
static float mirrorStrength = c[242].z;
static float sunShare = c[242].w; // how much of the light the sun is
static float3 highlightColour = c[243].xyz;
static float foamStrength = c[243].w;
static float4 secondHighlightColour = c[244]; // and how much of the highlights goes into the alpha
static float highlightSharpness = c[245].x;
static float secondHighlightSharpness = c[245].y;
static float murkiness = c[245].z;
static float bending = c[245].w;
static float3 secondLight = c[246].xyz;
static float3 light = c[247].xyz;
static float farPhase = c[248].x;
static float closePhase = c[248].y;
static float farScale = c[248].z;
static float closeScale = c[248].w;
static float2 depthToView = c[249].zw;
static float time = c[253].y;
static float3 eye = c[254].xyz;
static float4 simulatedArea = c[255]; // on the sheet: the first and last u, then v

static const uint kLiveRipples = 129;
static const uint kHasHoles = 130;
static const uint kWithoutMirror = 134;

Texture2DArray<float4> waveVolume : register(t0); // red: the height, green: the foam, blue: how light the colour is
Texture2D<float4> ripples : register(t1);
Texture2DArray<float4> rippleFrames : register(t1);
Texture2D<float4> skyColours : register(t2);
Texture2D<float4> foam : register(t3);
Texture2D<float4> waveMap : register(t4); // red: the shore's colour, green: the waves' phase, alpha: how near the shore
Texture2D<float4> shoreMap : register(t5); // red and green: which way the shore is, blue: holes
Texture2D<float4> mirrored : register(t6);
Texture2D<float4> scene : register(t7);
Texture2D<float4> sceneDepth : register(t8);
Texture2DArray<float4> normalVolume : register(t9);
Texture2D<float4> simulatedNormals : register(t16);
SamplerState waveSampler_linear_miplinear_volumelinear_aniso4 : register(s0);
SamplerState rippleSampler_linear_miplinear : register(s1);
SamplerState rippleFrameSampler_linear_miplinear_volumelinear : register(s1);
SamplerState skySampler_linear_miplinear : register(s2);
SamplerState foamSampler_linear_miplinear : register(s3);
SamplerState mapSampler_linear_miplinear : register(s4);
SamplerState shoreSampler_linear_miplinear : register(s5);
SamplerState mirrorSampler_linear_miplinear : register(s6);
SamplerState sceneSampler_point : register(s7);
SamplerState depthSampler_point : register(s8);
SamplerState closeSampler_linear_miplinear_volumelinear_aniso2 : register(s9);
SamplerState farSampler_linear_miplinear_volumelinear_aniso4_t9 : register(s10);
SamplerState plainWaveSampler_linear_miplinear_volumelinear_t0 : register(s11);
SamplerState simulatedSampler_linear_t16 : register(s12);

// Adds the ripples of the water that the player pushes around, which end before the edges of their area.
float3 WithLiveRipples(float3 normal, float2 onSheet)
{
    const float2 place = (onSheet - simulatedArea.xz) / (simulatedArea.yw - simulatedArea.xz);
    const float fade = 1.0 - saturate((length(place * 2.0 - 1.0) - 0.8) * 5.0);
    const float2 sides = Arranged(simulatedNormals.Sample(simulatedSampler_linear_t16, place), 16).xy * 2.0 - 1.0;
    normal.xz += Normalized(float3(sides.x, 1.0 - dot(sides, sides), sides.y)).xz * fade;
    return normalize(normal);
}

struct Normals
{
    float3 close; // the small waves'
    float3 both;  // the large waves' on top of it
};

Normals WaveNormals(float3 world, float2 onSheet, float3 closePlace)
{
    const float3 farPlace = float3(world.xz * farScale, farPhase);
    const float2 close =
        SampleStack(normalVolume, closeSampler_linear_miplinear_volumelinear_aniso2, closePlace, 9).xy;
    const float2 far =
        SampleStack(normalVolume, farSampler_linear_miplinear_volumelinear_aniso4_t9, farPlace, 9).xy;

    Normals normals;
    normals.close = UnpackNormal(close);
    if (Switch(kLiveRipples))
        normals.close = WithLiveRipples(normals.close, onSheet);
    const float3 n = normals.close;
    const float3 tangent = Normalized(float3(0.0, -n.z, n.y));
    const float3 binormal = Normalized(float3(n.z * n.z - n.y * n.y, n.x * n.y, 0.0));
    const float3 bump = UnpackNormal(far);
    normals.both = Normalized(tangent * bump.x + n * bump.y + binormal * bump.z);
    return normals;
}

// The normal of a ripple with that slope, which lies along the shore.
float3 ShoreNormal(float2 towardsShore, float slope)
{
    const float2 along = Normalized(towardsShore * 2.0 - 1.0) * -slope;
    return Normalized(float3(along.x, 1.0, along.y));
}

float2 OnScreen(float3 world)
{
    const float4 position = float4(world, 1.0);
    const float2 clip = float2(dot(position, c[kClipRow]), dot(position, c[kClipRow + 1]));
    return clip / dot(position, c[kClipRow + 3]) * float2(0.5, -0.5) + 0.5;
}

float DepthInView(float3 world)
{
    const float4 position = float4(world, 1.0);
    return dot(position, c[kViewRow + 2]) / dot(position, c[kViewRow + 3]);
}

// How far behind the surface the scene is there.
float Behind(float2 place, float depth)
{
    const float sceneValue = Arranged(sceneDepth.Sample(depthSampler_point, place), 8).x;
    return depth - depthToView.y / (sceneValue + depthToView.x);
}

// Turns back what would lie outside of that range.
float TurnedBack(float value, float least, float greatest)
{
    return clamp(value, least, greatest) * 2.0 - value;
}

// Keeps to the part of the screen that is drawn, as the textures don't have the rest.
float KeepInPart(float y)
{
    if (screenPart.w != 0.0)
        y = TurnedBack(y, 0.0, 1.0);
    if (screenPart.x != 0.0)
        y = TurnedBack(y, 0.0, kUpperPart);
    if (screenPart.y != 0.0)
        y = TurnedBack(y, kUpperPart, 1.0);
    if (screenPart.z == 1.0)
        y = TurnedBack(y, 0.0, 16.0 / 15.0);
    if (screenPart.z == 3.0)
        y = TurnedBack(y, 0.0, 1.0 / 11.0);
    if (screenPart.z == 4.0)
        y = saturate(y - 1.0 / 11.0) * 2.05 + 2.0 / 11.0 - y;
    return y;
}

float3 Highlights(float3 bounced)
{
    return highlightColour * Power(saturate(dot(bounced, -light)), highlightSharpness) +
           secondHighlightColour.xyz * Power(saturate(dot(bounced, -secondLight)), secondHighlightSharpness);
}

float Sunlight(float3 normal)
{
    return lerp(1.0, saturate(dot(normal, -light)), sunShare);
}

// How much the surface mirrors, more the flatter it's looked at.
float MirrorShare(float3 look)
{
    const float flatness = 1.0 - abs(look.y);
    const float share = saturate(flatness * flatness * flatness * flatness * mirrorStrength);
    return max(min(share, mirrorRange.y), mirrorRange.x);
}

float3 SkyIn(float3 bounced)
{
    const float up = abs(bounced.y) * 0.5 + 0.5;
    return Arranged(skyColours.Sample(skySampler_linear_miplinear, up.xx), 2).xyz * skyStrength;
}

float3 FoamAt(float2 place)
{
    return Arranged(foam.Sample(foamSampler_linear_miplinear, place * foamScale + foamSpeed * time), 3).xyz;
}

// How much is seen through that much water, less where a ripple breaks.
float Clearness(float behind, float breaking)
{
    return saturate(min(saturate(exp2(-abs(behind * murkiness))), 0.7) - breaking * 0.25);
}

float4 Finished(float3 colour, float3 behind, float clearness, float3 highlights)
{
    return Tested(float4(lerp(colour, behind, clearness) + highlights, secondHighlightColour.w * highlights.x));
}

float4 Water(PixelInput input) : SV_Target0
{
    const float3 world = input.texcoord0.xyz;
    const float2 onSheet = input.texcoord1.xy;
    const float4 map = Arranged(waveMap.Sample(mapSampler_linear_miplinear, onSheet), 4);
    const float3 shoreValue = Arranged(shoreMap.Sample(shoreSampler_linear_miplinear, onSheet), 5).xyz;
    const float3 closePlace = float3(world.xz * closeScale, map.y * closePhaseSpread + closePhase);
    const float3 wave =
        SampleStack(waveVolume, waveSampler_linear_miplinear_volumelinear_aniso4, closePlace, 0).xyz;
    const Normals waves = WaveNormals(world, onSheet, closePlace);
    if (Switch(kHasHoles) && shoreValue.z != 0.0)
        discard;

    const float shore = map.w;
    const float phase = shore * kRipplesToShore - rippleSpeed * time;
    const float3 ripple = Arranged(ripples.Sample(rippleSampler_linear_miplinear, phase.xx), 1).xyz;
    const float3 shoreNormal = ShoreNormal(shoreValue.xy, ripple.x * 2.0 - 0.012);
    const float3 closeNormal = Normalized(lerp(waves.close, shoreNormal, shore));
    const float3 normal = Normalized(lerp(waves.both, shoreNormal, shore));
    const float3 look = Normalized(world - eye);

    // What lies behind is bent by the waves, unless something in front of the water is there.
    const float depth = DepthInView(world);
    const float2 straight = OnScreen(world);
    const float straightBehind = Behind(straight, depth);
    const float hiding = abs(straightBehind) * kPerDistance;
    const float2 bent = straight + waves.both.xz * bending * saturate(hiding);
    const float2 seen = float2(bent.x, KeepInPart(bent.y));
    float behind = Behind(seen, depth) * kPerDistance;
    if (behind - hiding - leastBehind < 0.0)
        behind = hiding;
    const float3 sceneColour = Arranged(scene.Sample(sceneSampler_point, seen), 7).xyz;

    float3 colour = wave.z * ownColour + darkColour;
    colour += map.x * saturate(wave.x + shoreColour.w) * shoreColour.xyz;
    if (!Switch(kWithoutMirror))
        colour = lerp(colour, Arranged(mirrored.Sample(mirrorSampler_linear_miplinear, bent), 6).xyz,
                      MirrorShare(look));
    colour += SkyIn(reflect(look, closeNormal));

    // Foam is on the waves, on the ripples and where the water is shallow.
    const float deepness = saturate((log2(abs(straightBehind) + 1.0) + 1.0) * shallowFalloff);
    const float shallowness = (1.0 - deepness) * (1.0 - deepness);
    const float nearShore = saturate(shore - 0.5) * saturate(wave.x * 2.0 + 0.25) + shallowness;
    const float foaming = (nearShore * ripple.z * ripple.z + wave.y) * foamStrength;
    colour += FoamAt(closePlace.xy) * foaming;
    colour *= Sunlight(closeNormal);

    const float clearness = saturate(Clearness(behind, saturate(ripple.y * shore)) + shallowness * shallowClearness);
    return Finished(colour, sceneColour, clearness, Highlights(reflect(look, normal)));
}

// With animated ripples, for a screen that is drawn in two parts.
float4 WaterWithRippleFrames(PixelInput input) : SV_Target0
{
    const float3 world = input.texcoord0.xyz;
    const float2 onSheet = input.texcoord1.xy;
    const float4 map = Arranged(waveMap.Sample(mapSampler_linear_miplinear, onSheet), 4);
    const float3 shoreValue = Arranged(shoreMap.Sample(shoreSampler_linear_miplinear, onSheet), 5).xyz;
    const float3 closePlace = float3(world.xz * closeScale, map.y * closePhaseSpread + closePhase);
    const float2 wave =
        SampleStack(waveVolume, waveSampler_linear_miplinear_volumelinear_aniso4, closePlace, 0).yz;
    const float waveHeight =
        SampleStack(waveVolume, plainWaveSampler_linear_miplinear_volumelinear_t0, closePlace, 0).x;
    const Normals waves = WaveNormals(world, onSheet, closePlace);
    if (Switch(kHasHoles) && shoreValue.z != 0.0)
        discard;

    const float shore = map.w;
    const float3 ripplePlace = float3(shore, shore, rippleSpeed);
    const float3 ripple =
        SampleStack(rippleFrames, rippleFrameSampler_linear_miplinear_volumelinear, ripplePlace, 1).xyz;
    const float3 shoreNormal = ShoreNormal(shoreValue.xy, ripple.z * 2.0 - 1.0);
    const float3 closeNormal = Normalized(lerp(waves.close, shoreNormal, shore));
    const float3 normal = Normalized(lerp(waves.both, shoreNormal, shore));
    const float3 look = Normalized(world - eye);

    const float depth = DepthInView(world);
    const float2 straight = OnScreen(world);
    const float hiding = abs(Behind(straight, depth)) * kPerDistance;
    float2 seen = straight + waves.both.xz * 0.12 * bending * saturate(hiding);
    if (screenPart.w != 0.0)
        seen.y = TurnedBack(seen.y, 0.0, 1.0);
    else
        seen.y = Switch(128) ? TurnedBack(seen.y, 0.0, kUpperPart) : TurnedBack(seen.y, kUpperPart, 1.0);
    const float3 mirroredColour = Arranged(mirrored.Sample(mirrorSampler_linear_miplinear, seen), 6).xyz;
    float behind = Behind(seen, depth) * kPerDistance;
    if (behind - hiding - leastBehind < 0.0)
    {
        seen = straight;
        behind = hiding;
    }
    const float3 sceneColour = Arranged(scene.Sample(sceneSampler_point, seen), 7).xyz;

    float3 colour = wave.y * ownColour + darkColour;
    colour += map.x * saturate(waveHeight + shoreColour.w) * shoreColour.xyz;
    colour = lerp(colour, mirroredColour, MirrorShare(look));
    colour += SkyIn(reflect(look, closeNormal));
    colour += FoamAt(closePlace.xy) * (wave.x + ripple.y) * foamStrength;
    colour *= Sunlight(closeNormal);

    const float clearness = Clearness(behind, saturate(ripple.x * shore));
    return Finished(colour, sceneColour, clearness, Highlights(reflect(look, normal)));
}

// Shows the light on the simulated ripples, and blue around them.
float4 ShowLiveRipples(PixelInput input) : SV_Target0
{
    const float2 place = (input.texcoord1.xy - simulatedArea.xz) / (simulatedArea.yw - simulatedArea.xz);
    const float2 sides = Arranged(simulatedNormals.Sample(simulatedSampler_linear_t16, place), 16).xy * 2.0 - 1.0;
    const float3 normal = normalize(float3(sides.x, 1.0 - dot(sides, sides), sides.y));
    const bool isInside = all(place == saturate(place));
    return Tested(isInside ? float4(saturate(dot(normal, -light)).xxx, 0.0) : float4(0.1, 0.1, 0.6, 0.0));
}
