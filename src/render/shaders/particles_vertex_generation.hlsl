#include "vertex.hlsli"
#include "memory.hlsli"

// Makes the queued particles on the GPU: each point is a GpuParticleRecord, and its particle goes into the vertices
// that the draws use. The constants and the four streams are ParticleSystem_vf3_helper_821F88B0's.

Texture2D<float4> noise : register(t0);
SamplerState noiseSampler_point : register(s0);

RWByteAddressBuffer memory128 : register(u4); // the four streams are the same vertices in other formats

static const uint kNoiseSize = 128;
static const uint kFirstEmitter = 133;
static const float kNextRandom = 69621.0;
static const float kSizeScale = 5.1; // 255 over the largest size, 50
static const float kSpinScale = 13.475119; // 127 over 3 pi
static const float kNoSpin = 127.0;
static const uint kWholeNumbers = 2;

static float4 floatStream = c[128]; // whose elements are two floats, or four for the coloured ones
static float4 halfStream = c[129];
static float4 byteStream = c[130];
static float4 singleStream = c[131];
static float2 seeds = c[132].xy;
static float nextVertex = c[132].z;
static float vertexCount = c[132].w;

struct RecordInput
{
    float3 position : POSITION0;
    float3 stride : POSITION1;
    float3 axis : NORMAL0;
    float3 sideAxis : TANGENT0;
    float3 upAxis : BINORMAL0;
    float3 velocity : TEXCOORD0;
    float4 batch : TEXCOORD1; // the emitter, the effect's strength, the time and the place in the batch
};

// Random numbers

float4 FirstRandom(uint number)
{
    const float start = (number * seeds.x + seeds.y) / kNoiseSize;
    const float2 where = float2(frac(start), frac(floor(start) / kNoiseSize));
    return Arranged(noise.SampleLevel(noiseSampler_point, where, 0.0), 0);
}

float4 Next(float4 random)
{
    return frac(kNextRandom * random);
}

float Between(float2 range, float random)
{
    return range.x + (range.y - range.x) * random;
}

// Two ranges, (x, y) and (z, w).
float2 Between(float4 ranges, float2 random)
{
    return ranges.xz + (ranges.yw - ranges.xz) * random;
}

// What all three kinds begin with

struct NewParticle
{
    uint settings; // the emitter's first constant
    uint slot;     // the vertex
    bool isCone;
    float scale;
    float3 position;
    float3 direction;
    float4 random;
};

float3 ConeDirection(float3 axis, float spread, float4 random)
{
    const float3 around = cross(axis, normalize(random.xyw * 2.0 - 1.0));
    return normalize(axis * (spread * random.z * 2.0 - spread) + around);
}

float3 DiscDirection(RecordInput input, float spread, float4 random)
{
    const float2 offset = normalize(random.xy * 2.0 - 1.0) * spread * random.z;
    return normalize(input.axis + input.sideAxis * offset.x + input.upAxis * offset.y);
}

// The scale is the emitter's, whose place among its settings depends on the kind.
NewParticle Begin(RecordInput input, uint id, uint settingCount, uint scaleSetting, uint scaleComponent)
{
    const uint number = id + baseVertex;
    NewParticle particle;
    particle.settings = kFirstEmitter + uint(input.batch.x * settingCount + 0.5);
    particle.scale = c[particle.settings + scaleSetting][scaleComponent];
    float slot = nextVertex + number;
    if (slot > vertexCount)
        slot -= vertexCount;
    particle.slot = uint(slot);

    const float4 least = c[particle.settings];
    const float4 most = c[particle.settings + 1];
    float4 random = FirstRandom(number);
    particle.position = input.position + input.stride * input.batch.w +
                        (least.xyz + (most.xyz - least.xyz) * random.xyz) * particle.scale;
    random = Next(random);
    particle.isCone = most.w > 0.0;
    if (particle.isCone)
        particle.direction = ConeDirection(input.axis, least.w, random);
    else
        particle.direction = DiscDirection(input, least.w, random);
    particle.random = Next(random);
    return particle;
}

// Writing: a half4 has its first and second pair the other way round in Export.

void ExportHalves(uint element, float4 value)
{
    Export(memory128, halfStream, element, value.yxwz);
}

// Values from 0 to 255. The game's stream takes whole numbers, which Export doesn't know.
void ExportBytes(uint element, float4 value)
{
    const bool isWhole = (asuint(byteStream.z) >> 16 & 7) == kWholeNumbers;
    Export(memory128, byteStream, element, isWhole ? value / 255.0 : value);
}

VertexOutput GeneratePosVelAccel(RecordInput input, uint id : SV_VertexID)
{
    const NewParticle particle = Begin(input, id, 7, 6, 1);
    const float4 speeds = c[particle.settings + 2];
    const float4 alphaRanges = c[particle.settings + 3];
    const float4 sizeAndLife = c[particle.settings + 4];
    const float4 axisRanges = c[particle.settings + 5];
    const float gravity = c[particle.settings + 6].x;

    float4 random = particle.random;
    const float2 motion = Between(speeds, random.xy);
    const float2 alphas = Between(alphaRanges, random.zw) * input.batch.y;
    float3 velocity = particle.direction * motion.x + input.velocity;
    float3 acceleration = particle.direction * motion.y - float3(0.0, gravity, 0.0);
    random = Next(random);
    if (particle.isCone)
    {
        const float2 along = Between(axisRanges, random.xy);
        velocity += input.axis * along.x;
        acceleration += input.axis * along.y;
    }
    const float2 sizeLife = Between(sizeAndLife, random.zw);

    const uint element = particle.slot * 5;
    const float birth = input.batch.z;
    Export(memory128, floatStream, element, float4(particle.position.xy, 0.0, 0.0));
    Export(memory128, floatStream, element + 1, float4(particle.position.z, particle.scale * sizeLife.x, 0.0, 0.0));
    Export(memory128, floatStream, element + 4, float4(birth, birth + sizeLife.y, 0.0, 0.0));
    ExportHalves(element + 2, float4(velocity * particle.scale, alphas.x));
    ExportHalves(element + 3, float4(acceleration * particle.scale, alphas.y));

    VertexOutput output = (VertexOutput)0;
    Place(output, float4(0.0, 0.0, 0.0, 7.0));
    return output;
}

// Two sizes, the angle and the spin, from 0 to 255. Half of the particles spin the other way round.
float4 SizesAndTurn(NewParticle particle, float2 sizeRandom, float2 turnRandom, float signRandom)
{
    const float2 sizes = Between(c[particle.settings + 4], sizeRandom) * kSizeScale * particle.scale;
    float2 turn = Between(c[particle.settings + 7], turnRandom);
    if (signRandom <= 0.5)
        turn.y = -turn.y;
    turn.y = turn.y * kSpinScale + kNoSpin;
    return min(float4(sizes, max(turn, 0.0)), 255.0);
}

// Along the emitter's direction, and for a cone along its axis too.
float3 ThetaVelocity(RecordInput input, NewParticle particle, float speedRandom, float axisRandom)
{
    float3 velocity = particle.direction * Between(c[particle.settings + 2].xy, speedRandom) + input.velocity;
    if (particle.isCone)
        velocity += input.axis * Between(c[particle.settings + 6].xy, axisRandom);
    return velocity * particle.scale;
}

VertexOutput GenerateTheta(RecordInput input, uint id : SV_VertexID)
{
    const NewParticle particle = Begin(input, id, 8, 5, 2);
    const float4 random = particle.random;
    const float4 again = Next(float4(random.x, Next(random).y, random.zw));
    const float2 alphas = Between(c[particle.settings + 3], random.zw) * input.batch.y;
    const float life = Between(c[particle.settings + 5].xy, again.z);
    const float3 velocity = ThetaVelocity(input, particle, random.y, again.w);
    const float2 turnRandom = float2(random.x, Next(random).y);

    const uint element = particle.slot * 4;
    Export(memory128, floatStream, element, float4(particle.position.xy, 0.0, 0.0));
    Export(memory128, floatStream, element + 1, float4(particle.position.z, 0.0, 0.0, 0.0));
    ExportHalves(element + 2, float4(velocity, life));
    ExportHalves(element + 3, float4(alphas, 0.0, 0.0));
    ExportBytes(particle.slot * 8 + 3, SizesAndTurn(particle, again.xy, turnRandom, Next(again).w));
    Export(memory128, singleStream, particle.slot * 8 + 7, float4(input.batch.z, 0.0, 0.0, 0.0));

    VertexOutput output = (VertexOutput)0;
    Place(output, float4(255.0, 0.0, 127.0, kSpinScale));
    return output;
}

VertexOutput GenerateThetaColoured(RecordInput input, uint id : SV_VertexID)
{
    const NewParticle particle = Begin(input, id, 10, 5, 2);
    const float4 random = particle.random;
    const float2 turnRandom = Next(random).xy;
    const float4 again = Next(float4(turnRandom, random.zw));
    const float2 scaleAndAdd = Between(c[particle.settings + 9], random.zw);
    const float alpha = Between(c[particle.settings + 3].xy, random.y) * input.batch.y;
    const float4 colour = saturate(float4(c[particle.settings + 8].xyz * scaleAndAdd.x + scaleAndAdd.y, alpha));
    const float life = Between(c[particle.settings + 5].xy, again.z);
    const float3 velocity = ThetaVelocity(input, particle, random.x, again.w);

    Export(memory128, floatStream, particle.slot * 2, float4(particle.position, 0.0));
    ExportHalves(particle.slot * 4 + 2, float4(velocity, life));
    ExportBytes(particle.slot * 8 + 3, SizesAndTurn(particle, again.xy, turnRandom, Next(again).w));
    ExportBytes(particle.slot * 8 + 6, colour.zyxw * 255.0);
    Export(memory128, singleStream, particle.slot * 8 + 7, float4(input.batch.z, 0.0, 0.0, 0.0));

    VertexOutput output = (VertexOutput)0;
    Place(output, float4(255.0, 3.0, 127.0, kSpinScale));
    return output;
}
