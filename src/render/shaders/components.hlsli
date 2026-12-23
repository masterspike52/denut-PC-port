// For pixel.hlsli and vertex.hlsli, once they have the draw's constants.

float Component(float4 value, uint place)
{
    return place < 4 ? value[place] : float(place) - 4.0;
}

// A texture's value with its components where its fetch constant wants them.
float4 Arranged(float4 value, uint constant)
{
    const uint places = textureComponents[constant / 4][constant % 4];
    if (places == 0)
        return value;
    return float4(Component(value, places & 7), Component(value, places >> 3 & 7), Component(value, places >> 6 & 7),
                  Component(value, places >> 9 & 7));
}

// The bits that render::StackBits adds to a texture's components.
static const uint kStackBlends = 0x1000;
static const uint kStackEnds = 0x2000; // its last layer isn't followed by the first

// The two layers next to a third coordinate, which goes from 0 to 1 over all of them, and how much of the second.
float3 LayersAt(Texture2DArray<float4> stack, float at, uint constant)
{
    float3 size;
    stack.GetDimensions(size.x, size.y, size.z);
    const uint bits = textureComponents[constant / 4][constant % 4];
    const float place = at * size.z;
    float2 layers = floor(place) + float2(0.0, 1.0);
    if (bits & kStackEnds)
        layers = clamp(layers, 0.0, size.z - 1.0);
    else
        layers -= floor((layers + 0.5) / size.z) * size.z;
    return float3(layers, bits & kStackBlends ? frac(place) : 0.0);
}

float4 SampleStack(Texture2DArray<float4> stack, SamplerState with, float3 at, uint constant)
{
    const float3 layers = LayersAt(stack, at.z, constant);
    return Arranged(lerp(stack.Sample(with, float3(at.xy, layers.x)), stack.Sample(with, float3(at.xy, layers.y)),
                         layers.z), constant);
}

float4 SampleStackLevel(Texture2DArray<float4> stack, SamplerState with, float3 at, float level, uint constant)
{
    const float3 layers = LayersAt(stack, at.z, constant);
    return Arranged(lerp(stack.SampleLevel(with, float3(at.xy, layers.x), level),
                         stack.SampleLevel(with, float3(at.xy, layers.y), level), layers.z), constant);
}

// Zeros stay zeros.
float2 Normalized(float2 v)
{
    return v * min(rsqrt(dot(v, v)), 3.402823e+38);
}

float3 Normalized(float3 v)
{
    return v * min(rsqrt(dot(v, v)), 3.402823e+38);
}
