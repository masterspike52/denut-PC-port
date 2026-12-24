#include "model_vertex.hlsli"

// The vertices of nearly every model, once for draws that bring all they need and once for kept models (KEPT_MODEL).

static float3 eye = c[25].xyz;
static float3 pushAmounts = c[26].xyz; // in all, then the least and how much more towards the direction
static float4 pushDirection = c[27];   // and how much of it there is
static float4 brush = c[33];           // where it is and how strong
static float3 brushDirection = c[34].xyz;
static float3 brushReach = c[35].xyz; // sideways, down, and how far down

float3 ShapeOffsets(uint number)
{
#ifdef KEPT_MODEL
    return 0.0;
#else
    const uint size = wholeFloats ? 12 : 8;
    float3 sum = 0.0;
    [unroll]
    for (uint i = 0; i < kMostShapes; ++i)
    {
        if (i < shapeCount)
            sum += ReadPoint(shapes[i], number * size) * c[shapeWeights + i / 4][i % 4];
    }
    return sum;
#endif
}

// Out along the normal, more of it on the side of a direction.
float3 Pushed(float3 position, float3 normal)
{
    const float3 towards = Normalized(pushDirection.xyz * pushDirection.w + normal);
    const float much = dot(towards, normal) * pushAmounts.z + pushAmounts.y;
    return position + lerp(normal, towards, much) * OwnConstant(push).x * pushAmounts.x;
}

// Away from what brushes against it, more so the higher it is.
float3 Swayed(float3 position, float height)
{
    const float away = length((position - brush.xyz) * float3(1.0, 0.2, 1.0));
    const float2 near = (brushReach.xy - away) * height;
    position += brushDirection * saturate(near.x * height * lean * brush.w);
    position.y -= max(near.y * duck, 0.0) * brushReach.z;
    return position;
}

float2 PlacesOf(uint places)
{
    const uint set = places & 0xFF;
    const uint row = places >> 8;
    if (set == kNone)
        return 0.0;
    const float2 read = ReadPlaces(set);
    return row == kNone ? read
                        : float2(dot(float3(read, 1.0), OwnConstant(row).xyw),
                                 dot(float3(read, 1.0), OwnConstant(row + 1).xyw));
}

VertexOutput main(uint id : SV_VertexID)
{
    VertexOutput output = (VertexOutput)0;
    uint number = id + baseVertex;
    const float3x4 copy = FindCopy(number);
    at = number * stride;

    const float3 own = ReadPoint(vertices, at);
    precise float3 position = own + ShapeOffsets(number);
    const float3 ownNormal = normalOffset == kNone ? 0.0 : ReadDirection(vertices, at + normalOffset).xyz;
    float3 normal = ownNormal;
    const float4 ownTangent = tangentOffset == kNone ? 0.0 : ReadDirection(vertices, at + tangentOffset);
    float3 tangent = ownTangent.xyz;
    float3 binormal = binormalOffset == kNone ? 0.0 : ReadDirection(vertices, at + binormalOffset).xyz;
    if (batched)
    {
        position = mul(copy, float4(position, 1.0));
        normal = mul((float3x3)copy, normal);
        tangent = mul((float3x3)copy, tangent);
        binormal = mul((float3x3)copy, binormal);
    }
    if (binormalOffset == kNone)
        binormal = Normalized(cross(tangent, normal)) * ownTangent.w;
    if (bonesOffset != kNone)
    {
        const float3x4 skin = Skin();
        position = mul(skin, float4(position, 1.0));
        normal = Normalized(mul((float3x3)skin, normal));
        tangent = Normalized(mul((float3x3)skin, tangent));
        binormal = Normalized(mul((float3x3)skin, binormal));
    }
    if (push != kNone)
        position = Pushed(position, pushUnturned ? ownNormal : normal);
    if (lean != 0.0)
        position = Swayed(position, own.y);

    precise float4 clip = mul(ToClip(), float4(position, 1.0));
    clip.z += depthOffset;
#ifdef KEPT_MODEL
    motion = float4x4(placeRows[8], placeRows[9], placeRows[10], placeRows[11]);
#endif
    Place(output, clip);

    const float3x4 toWorld = ToWorld();
    const float3 world = mul(toWorld, float4(position, 1.0));
    const float3x3 frame = transpose(mul((float3x3)toWorld, transpose(float3x3(binormal, tangent, normal))));
    float4 values[kOutputs];
    [unroll]
    for (uint i = 0; i < kOutputs; ++i)
    {
        const uint4 what = outputs[i];
        values[i] = 0.0;
        if (what.x == kPlaces)
            values[i] = float4(PlacesOf(what.z), PlacesOf(what.w).yx);
        else if (what.x == kWorld)
            values[i] = float4(world, 1.0);
        else if (what.x == kNormal)
            values[i].xyz = frame[2];
        else if (what.x == kFrame)
            values[i].xyz = float3(frame[0][what.y], frame[1][what.y], frame[2][what.y]);
        else if (what.x == kEyeInFrame)
            values[i].xyz = mul(frame, eye - world);
        else if (what.x == kColour)
            values[i] = ReadUnits4(vertices, at + colourOffsets[what.y]);
    }
    SetOutputs(output, values);
    return output;
}
