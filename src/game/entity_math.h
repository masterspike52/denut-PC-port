#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

struct Camera;
struct Entity;
struct RenderGraph;
struct ModelInstance;
struct Object;
struct SkeletonBone;

// The identity matrix the bone lookups fall back to; static initialiser 0x82CEFB70 builds it.
extern const Matrix44 g_identityMatrix;

// What an entity's bone slot points to: hasNoBones set means no bones, else one matrix a bone from 0x10.
struct EntityBones
{
    int32_t hasNoBones; // 0x00
    uint16_t boneCount; // 0x04, the bone count
    uint8_t unk06[6];
    uint32_t vertexBuffer; // 0x0C, the vertex buffer header after the bones
    Matrix44 matrices[1];  // 0x10, transposed
};

// What an entity sound point's modelNode points to: a frame in a bone's space, its columns stored as rows.
struct ModelNode
{
    uint8_t kind[2]; // 0x00
    int16_t bone;    // 0x02, the bone, negative for none
    float xAxisX;    // 0x04
    float yAxisX;    // 0x08
    float zAxisX;    // 0x0C
    float x;      // 0x10, x
    float xAxisY; // 0x14
    float yAxisY; // 0x18
    float zAxisY; // 0x1C
    float y;      // 0x20, y
    float xAxisZ; // 0x24
    float yAxisZ; // 0x28
    float zAxisZ; // 0x2C
    float z;      // 0x30, z
    float turnAxis[3]; // 0x34, the axis of a further turn a vehicle block's points take
    float turnAngle;   // 0x40, and its angle
};

struct TextureAsset;
struct D3DIndexBuffer;
struct D3DPixelShader;
struct D3DTexture;
struct D3DVertexBuffer;
struct D3DVertexShader;

// A piece of a water grid cell, 16 bytes on the Xbox: a flat height over triangleCount triangles of (x, z) pairs.
struct LevelWaterGridPiece
{
    float height;          // 0x00, the height
    int32_t stopsSearch;   // 0x04, 1 for a piece that only stops the search when above the point
    int32_t triangleCount; // 0x08, the triangle count
    uint32_t triangles;    // 0x0C, the address of six floats a triangle
};
struct LevelWaterGridCell
{
    int32_t pieceCount; // 0x00, the piece count
    uint32_t pieces;    // 0x04, the address of the LevelWaterGridPiece array
};
// One of a water grid's draws, 36 bytes on the Xbox: indexCount indices from firstIndex.
struct LevelWaterGridRange
{
    uint8_t unk00[4];
    uint32_t indexCount; // 0x04, the index count; skipped when 0
    uint32_t firstIndex; // 0x08, the first index
    uint8_t unk0C[0x18];
};
// A water sheet's grid of flat pieces: an entry of a model's chunk 38, 160 bytes, addresses as the asset holds them.
struct LevelWaterGrid
{
    int32_t waterEntry;  // 0x00, the water entry it belongs to
    int32_t bufferCount; // 0x04, the grid buffers
    uint32_t ranges;     // 0x08, the address of the LevelWaterGridRange array, one a grid buffer
    int32_t vertexCount; // 0x0C, the vertex count
    uint32_t vertices;   // 0x10, the address of the vertices, 12 bytes each
    uint8_t unk14[0xC];
    Vec4 corners[4]; // 0x20, the sheet's four corners
    Vec4 origin;     // 0x60, its corner; x and z are used
    uint8_t unk70[0x10];
    Vec4 cellSize;       // 0x80, the cell size
    int32_t columnCount; // 0x90, the columns
    int32_t rowCount;    // 0x94, the rows, also the stride the cells are indexed by
    uint32_t cells;      // 0x98, the address of the LevelWaterGridCell array
    uint8_t unk9C[4];
};
static_assert(sizeof(LevelWaterGrid) == 0xA0);

// A model's chunk 38: the water grids.
struct LevelWaterGridChunk
{
    int32_t gridCount; // 0x00, the grid count
    uint32_t grids;    // 0x04, the address of the LevelWaterGrid array
};

// A level's water: bodyCount bodies, each asked for its height over a point. Offsets in comments are the Xbox's.
struct LevelWaterSheet
{
    int32_t index; // 0x00, its entry in the water's sheets
    uint8_t unk04[0xC];
    int32_t isBuilt;             // 0x10, set once LevelWater_BuildBody has built it
    int32_t hasDrawn;            // 0x14, clear until its first draw call, which only sets it
    int32_t usesOwnPixelShader;  // 0x18, set to draw with pixelShader and extraTextures's textures
    int32_t usesOwnVertexShader; // 0x1C, set to draw with vertexShader and turns's turns
    Vec4 eye;      // 0x20, the eye the draw last used, snapped to eyeSnapX and eyeSnapZ
    Vec4 corner;   // 0x30, the sheet's corner; its y is the surface height
    Vec4 cornerU;  // 0x40, the corner along u
    Vec4 cornerV;  // 0x50, the corner along v
    Vec4 cornerUV; // 0x60, the fourth corner
    float swellTime; // 0x70
    const TextureAsset* swellVolume;    // 0x74, sampler 0's
    const TextureAsset* swellNormals;          // 0x78, sampler 9's
    const TextureAsset* skyColours;          // 0x7C, sampler 2's
    const TextureAsset* foamTexture;          // 0x80, sampler 3's
    const TextureAsset* waveTexture;    // 0x84, sampler 4's
    const TextureAsset* holeMask;       // 0x88, the sized hole mask
    const TextureAsset* rippleFrames;   // 0x8C, the ripple frames
    const TextureAsset* currentFalloff; // 0x90, the current's falloff
    int32_t rippleWidth;      // 0x94, the ripple frames' width
    int32_t rippleRowCount;   // 0x98, their height
    int32_t rippleFrameCount; // 0x9C, their count
    uint8_t* rippleTexels;    // 0xA0, their green, a byte a texel, frame after frame
    int32_t swellStride;      // 0xA4, the swell volume's row stride
    int32_t swellRowCount;    // 0xA8, its rows a layer
    int32_t swellLayerCount;  // 0xAC, its layers, 12
    uint8_t* swellTexels;     // 0xB0, the swell volume, 12 layers of mip 3's red
    int32_t holeMaskStride;   // 0xB4, the hole mask's row stride
    int32_t holeMaskRowCount; // 0xB8, its rows
    int32_t holeMaskLayerCount;            // 0xBC, 1
    uint8_t* holeMaskTexels;  // 0xC0, the hole mask, its blue
    D3DPixelShader* pixelShader;   // 0xC4
    D3DVertexShader* vertexShader; // 0xC8
    int32_t extraTextureCount;     // 0xCC, extraTextures's count
    const TextureAsset** extraTextures; // 0xD0, bound from sampler 6 on
    int32_t activeTurnCount;          // 0xD4, turns's count
    int32_t waveTextureSize; // 0xD8, the wave texture's size
    int32_t swellVolumeSize; // 0xDC, the swell volume's
    int32_t holeMaskSize;    // 0xE0, the hole mask's, as the waves read it
    const uint8_t* swellLayerBlocks[12];  // 0xE4, the swell volume's layers as locked
    const uint8_t* waveBlocks;            // 0x114, the wave texture's DXT5 blocks
    const uint8_t** rippleFrameBlocks;    // 0x118, a ripple frame's DXT1 blocks each
    const uint8_t* holeMaskBlocks;        // 0x11C, the hole mask's blocks
    const uint8_t* holeMaskBlocksAgain;   // 0x120, likewise, locked again
    const uint8_t** currentFalloffBlocks; // 0x124, the current's falloff blocks first
    D3DVertexBuffer* sheetVertices; // 0x128, the sheet's 961 points, 48 bytes each
    D3DIndexBuffer* sheetIndices;   // 0x12C, what the sheet's prepass exports to, then its indices
    void* sheetExportStream;        // 0x130, the sheet's export stream, filled with 1.0
    uint32_t sheetEnabled; // 0x134, what LevelWater_SetLayerLevel puts back in the body's first layerEnabled
    const LevelWaterGrid* grid; // 0x138
    int32_t gridBufferCount;       // 0x13C, gridBuffers's count
    D3DVertexBuffer** gridBuffers; // 0x140, the grid's buffers, 36 bytes a vertex
    D3DIndexBuffer* gridIndices;   // 0x144, what the grid's prepass exports to, then its indices
    void* gridExportStream;        // 0x148, the grid's export stream
    uint32_t gridEnabled; // 0x14C, and in its second
    float swellScale;     // 0x150, the swell volume's scale over the ground
    float farWaveScale;
    float swellHeight;  // 0x158, the swell's height
    float rippleHeight; // 0x15C, the ripples'
    float rippleSpeed;  // 0x160, their speed
    float sheetShorePerDepth;       // 0x164, the sheet's
    float gridShorePerDepth;       // 0x168, the grid's
    float swellSpeed;   // 0x16C, with swellTime, the swell layer's offset
    float farWaveSpeed;
    float swellOffset; // 0x174, added to it
    float farWaveOffset;
    float piecesPerLength;
    float highlightSharpness;
    uint8_t highlightColour[4]; // 0x184, a colour
    float secondHighlightSharpness;
    uint8_t secondHighlightColour[4]; // 0x18C, a colour
    float murk;
    float distortion;
    float leastReflection;
    float mostReflection;
    float reflectionStrength;
    float highlightOpacity;
    float foamStrength; // 0x1A8, pixel bool 4 is set while it's above 0
    float sunShare;
    float swellPhaseSpread; // 0x1B0, the wave texture's green's share of it
    float foamScale;
    float foamSpeed;
    float blurByDistance;
    uint8_t shoreColour[4]; // 0x1C0, a colour
    float shoreHeightOffset;
    float skyStrength;
    float unk1CC;
    float leastBehind;
    float pullStrength;
    float greatestPullDistance;
    float pullExponent;
    float eyeSnapX; // 0x1E0, the eye's x is snapped to it while above 0
    float eyeSnapZ; // 0x1E4, and its z
    float screenMargin;
    uint8_t swellColour[4]; // 0x1EC, a colour
    uint8_t waterColour[4]; // 0x1F0, a colour
    float unk1F4;
    float unk1F8;
    float unk1FC;
    AssetId pixelShaderAsset;       // 0x200, the pixel shader, or none
    AssetId vertexShaderAsset;      // 0x204, the vertex shader, or none
    int32_t extraTextureAssetCount; // 0x208, extraTextureAssets's count
    AssetId extraTextureAssets[4];  // 0x20C, the textures bound from sampler 6 on
    int32_t turnCount;              // 0x21C, turns's count
    float turns[3][3];              // 0x220, the turns: x and z speeds, then degrees a second
    AssetId textureAssets[8];       // 0x244, the textures for swellVolume to currentFalloff
    int32_t hasNoHoles; // 0x264, pixel bool 2 is set while it's clear
    uint32_t waterKind; // 0x268
};
// Script command 125 copies 0x11C bytes of settings over swellScale on.
static_assert(offsetof(LevelWaterSheet, waterKind) + 4 - offsetof(LevelWaterSheet, swellScale) == 0x11C);
struct LevelWater;
struct LevelWaterBody
{
    uint8_t unk00[4];
    uint32_t layerEnabled[2]; // 0x04, layer 0's sheet and layer 1's grid are used while set
    struct
    {
        uint32_t flags;     // 0x00, flags: bit 31 picks targetHeight and speed, bit 30 is read with it
        float targetHeight; // 0x04
        float height;       // 0x08
        float speed;        // 0x0C
    } layers[2]; // 0x0C
    int32_t hasCurrent;    // 0x2C, set while it has a current
    float currentX;        // 0x30, the current's centre x
    float currentZ;        // 0x34, and z
    float currentStrength; // 0x38, its strength
    float currentRadius;   // 0x3C, its radius
    float currentDuration; // 0x40, its length of time
    float currentTime;     // 0x44, the time it has run; it ends once past currentDuration
    float currentEaseTime; // 0x48, the time it eases out over
    struct GameWorld* world; // 0x4C, its world
    LevelWater* water;       // 0x50, the water it belongs to
    LevelWaterSheet* sheet; // 0x54
};
struct LevelWater
{
    int32_t skipsBodies; // 0x00, the bodies are skipped while set
    struct GameWorld* world; // 0x04, its world; null for the current one
    int32_t bodyCount;               // 0x08, the body count
    LevelWaterBody* bodies[8];       // 0x0C, the bodies
    int32_t skipsDrawing[2];         // 0x2C, per viewport: set to skip drawing the water there
    struct Array* sheets;            // 0x34, entries whose 0x150 a keyframe records with event 47
    struct Array* pendingLevels;     // 0x38, 28-byte entries LevelWater_ApplyLevelRecord adds before there are bodies
    struct LevelWaterSurfaceSim* surfaceSim; // 0x3C, the surface simulation around the first player
    int32_t simSizeShift;            // 0x40, the sim is 1 << this across; script command 153 sets 0x40 to 0x74
    int32_t diffusionPasses;         // 0x44, the sim's diffusion passes
    float simShare;                  // 0x48, the share of the water's extent the sim spans
    float vectorDiffusion;           // 0x4C, the vector diffusion rate
    float scalarDiffusion;           // 0x50, the scalar diffusion rate
    float playerPush;                // 0x54, the player's push
    float pushReach;                 // 0x58, plus 0.3: how far above the water the push still reaches, in radii
    float evictionStrength;
    float evictionDensity;                 // 0x60
    float normalFlatness;
    float simFadeTime;  // 0x68, how long the sim then fades out over
    float simHoldTime;  // 0x6C, how long the sim runs on at full strength once the player leaves the water
    float densityDrift; // 0x70, 1 minus the density correction's strength
};

struct D3DSurface;
struct D3DVertexBuffer;
// 0xD0 bytes from Mem_Alloc: the water surface simulation that follows the first player, in a size-square texture.
struct LevelWaterSurfaceSim
{
    Vec4 corner;         // 0x00, the water's corner
    Vec4 cornerX;        // 0x10, the corner along x from it
    Vec4 cornerZ;        // 0x20, the corner along z
    Vec4 cornerXZ;       // 0x30
    Vec4 playerPosition; // 0x40, the player's position when the sim last ran
    struct GameWorld* world; // 0x50, the world
    LevelWater* water;          // 0x54, the water whose settings it runs with
    D3DTexture* stateTexture;   // 0x58, the sim's state, A16B16G16R16F
    D3DTexture* scratchTexture; // 0x5C, its scratch copy, G16R16F
    D3DTexture* normalMap;      // 0x60, the normal map the water samples, G8R8
    D3DTexture* densityTexture; // 0x64, half size R16F, where the density is averaged down
    D3DSurface* renderTarget;   // 0x68, the render target the passes draw into
    D3DSurface* unk6C;
    uint8_t unk70[0x30];
    D3DVertexBuffer* densityBuffer; // 0xA0, 16 bytes the density average is exported into
    float* averageDensity;          // 0xA4, its memory, kept locked; 0.5 to start with
    float timeSincePlayer;          // 0xA8, how long since the player was last in the water
    float simX;                     // 0xAC, the sim's x corner, snapped to its texels
    float simZ;                     // 0xB0, and its z corner
    float simU;                     // 0xB4, the sim's x within the water, 0 to 1 - simShare
    float simV;                     // 0xB8, and its z
    float simShare;                 // 0xBC, water->simShare when it last ran
    int32_t size;                   // 0xC0, the texels across
    int32_t isCleared;              // 0xC4, set once it has been cleared
    int32_t resetsPosition;         // 0xC8, set by the clear: the next run takes the player's place without moving
    uint8_t unkCC[4];
};
int32_t LevelWater_FindBodyForSheet(const LevelWater* water, int32_t entry); // 0x823853C0, its body, or -1
void LevelWater_ApplyLevelRecord(LevelWater* water, const uint32_t* record);          // 0x82385200, a 28-byte record
// Sets a body's layer and records it with event 48; mode bit 0 clear sets flag bit 31 and bit 1 sets bit 30.
void LevelWater_SetLayerLevel(LevelWater* water, int32_t body, int32_t layer, float value, float value2,
                          int32_t mode); // 0x82385458
// What LevelWater_GetHeight reports for the highest body; 8 bytes on the Xbox.
struct LevelWaterHit
{
    LevelWaterBody* body; // 0x00
    uint32_t waterKind;   // 0x04, the body's sheet->waterKind
};

float Math_Asin(float x);           // 0x82369908
float Math_Fabs(float x);           // 0x8221B710
float Math_Sqrt(float x);           // 0x8220A6A0
float Math_InverseSqrt(float x); // 0x821D37B0, 1 / sqrt(x)
bool Float_IsNearZero(float x);     // 0x82203720, under 1e-5 either way
bool Float_NearlyEqual(float a, float b, float epsilon); // 0x8223A310, within epsilon
void Vector3_Scale(const float* v, float* out, float scale); // 0x82236A08
float Math_Acos(float x);           // 0x821DE5A8, a series; 0 above 1 and pi below -1
float Quaternion_ToAxisAngle(const Vec4* q, float* axis); // 0x821DE4C8, the angle in (-pi, pi]
void Math_SinCosReducedByPi(float angle, float* sinOut, float* cosOut);                  // 0x82208340
void Quaternion_FromAxisAngle(const float* axis, float angle, Vec4* out); // 0x829FBB38, the rotation about it
// The rotation ScriptHandleKind_SendTransform packs: an 11-bit angle in [0, pi), then the axis as a compressed unit vector.
void Quaternion_DecompressAxisAngle(uint32_t packed, Vec4* out); // 0x825260C0
float Math_Atan2(float y, float x); // 0x82218288

// The inlined angles of a rotation, as Entity_GetWorldAngles takes them: pitch, roll, then yaw.
inline void QuaternionToAngles(const Vec4& q, float* out)
{
    constexpr float kEpsilon = 1e-6f; // flt_821099B8
    const float x2 = q.x * 2.0f;
    const float y2 = q.y * 2.0f;
    const float z2 = q.z * 2.0f;
    const float xx = q.x * x2;
    const float yy = q.y * y2;
    const float zz = q.z * z2;
    const float sinPitch = z2 * q.y - q.w * x2;
    const float rollY = q.w * y2 + z2 * q.x;
    const float rollX = 1.0f - (yy + xx);
    const float length = std::sqrt(rollX * rollX + rollY * rollY);
    if (!(length <= kEpsilon))
    {
        out[2] = Math_Atan2(y2 * q.x + q.w * z2, 1.0f - (zz + xx));
        out[0] = Math_Atan2(-sinPitch, length);
        out[1] = Math_Atan2(rollY, rollX);
    }
    else
    {
        out[2] = Math_Atan2(-(y2 * q.x - q.w * z2), 1.0f - (zz + yy));
        out[0] = Math_Atan2(-sinPitch, length);
        out[1] = 0.0f;
    }
}

float Math_Remap(float x, float x0, float x1, float y0, float y1); // 0x8222D9F0, clamped to y0..y1
void Color_UnpackArgb(uint32_t color, float* out);                // 0x8221D898, four floats
bool Math_AngleDiffWithin(float a, float b, float tolerance);     // 0x822646B8
bool EulerAngles_IsZero(const float* angles);                     // 0x82368BC0
float Angle_StepToward(float angle, float target, float speed, float time); // 0x823665E0
float* EulerAngles_Difference(float* out, const float* a, const float* b);      // 0x82368A98
bool EulerAngles_AreSameRotation(const float* a, const float* b);                // 0x82368C30
float Curve_Evaluate(float x, const float* keys, int32_t count, bool wrap); // 0x82366970
float CatmullRom_GetKeyIndices(uint32_t count, float t, uint16_t* prev, uint16_t* cur, uint16_t* next,
                               uint16_t* next2, bool wrap); // 0x82369730
float CatmullRom_SampleFloatArray(uint32_t count, const float* keys, bool wrap, float t); // 0x82369850
bool Vector3_ToPitchYaw(float* pitch, float* yaw, const Vec4& v); // 0x8221C6A8
bool Vector3_ToYaw(float* yaw, const Vec4& v);                     // 0x8222D8E0
bool Vector3_PitchAngle(float* pitch, const Vec4& v);              // 0x822037C0
bool Plane_IntersectSegment(const Vec4* normal, float offset, const Vec4* point, const Vec4* delta,
                            float* t); // 0x821E0420
void Euler_FromMatrixNormalized(float* out, const Matrix44& matrix); // 0x82218390
float* Euler_FromMatrixByValue(float* out, Matrix44 matrix);       // 0x823695B8, the same, returning out
void Quaternion_ToMatrix(const Vec4* q, Matrix44* out);              // 0x821E80D0
void Euler_FromMatrix(const Matrix44* matrix, uint32_t order, float* a, float* b, float* c);   // 0x82208F90
void Euler_FromQuaternion(const Vec4* q, uint32_t order, float* a, float* b, float* c);        // 0x82200460

void EntityBones_GetMatrix(Matrix44* out, const EntityBones* bones, int32_t index); // 0x82211A40
SkeletonBone* ModelInstance_GetSkeletonBone(void** instance, uint32_t index);                            // 0x82212020
void EntityBones_SetMatrix(EntityBones* bones, int32_t index, const Matrix44& m);         // 0x82217308
int32_t RenderGraph_GetBoneCount(const RenderGraph* graph);          // 0x8222B7B8
int32_t ModelInstance_GetBoneCount(void** instance);                                                  // 0x82210708
// angle turned toward target by its gap times gain, held between minStep and maxStep a second, wrapped to 0 to 2 pi.
float Angle_EaseToward(float angle, float target, float minStep, float maxStep, float gain,
                           float frameTime); // 0x82210520
int32_t Entity_GetSkeletonBoneIndex(const Entity* entity, int16_t bone); // 0x82219C48, its skeleton slot or -1
void ModelNode_GetPosition(const ModelNode* point, const Matrix44* matrix, const EntityBones* bones,
                          Vec4* out);                                                      // 0x821EE470
void Entity_GetBonePosition(Entity* entity, uint16_t index, Vec4* out);                      // 0x82220750
void Entity_GetBoneAngles(Entity* entity, uint16_t index, float* out);                     // 0x822366E8
Vec4 Vector3_RotateByEulerXYZ(const float* angles, const Vec4& v);                             // 0x82234CA8
bool Vehicle_GetBodyBox(Entity* vehicle, Vec4* min, Vec4* max, bool local);             // 0x82235310
void Entity_GetSoundPointForward(Entity* entity, int32_t index, Vec4* out);                 // 0x82231190

void SkeletonBone_GetWorldFrame(Matrix44* out, const EntityBones* bones, const Matrix44& transform,
                           const SkeletonBone* bone, uint16_t index); // 0x82282ED8
void Entity_GetBoneFrame(Matrix44* out, Entity* entity, uint16_t index); // 0x8229B8B0, a bone's frame in the world
void ModelNode_GetFrame(const ModelNode* point, const Matrix44* matrix, const EntityBones* bones,
                          Matrix44* out, int32_t local); // 0x82253E18
void Entity_GetFrameFromAttachPoints(Entity* entity, Matrix44* out, const ModelNode* point,
                                 const ModelNode* anchor); // 0x8229C308
bool avatar_Hide(Entity* entity, int32_t freeEnvironment);                              // 0x8229D650
struct GameWorld;
bool avatar_Show(Entity* entity, GameWorld* world);                                   // 0x8229D4A0
bool avatar_ShowInSlot(Entity* entity, GameWorld* world, int32_t slot);          // 0x8229D500
bool avatar_HideInSlot(Entity* entity, int32_t slot, int32_t freeEnvironment); // 0x8229D6B0
bool Entity_RemoveFromVisibleList(Entity* entity);                                            // 0x823A5D18
bool Entity_RemoveFromPhysicalList(Entity* entity, bool unk);                                  // 0x823A5D68
bool Entity_ReturnToVisibleList(Entity* entity);                                            // 0x823A5E00
void EntityAvatarFxMotionBlurParams_Init(void* params, Entity* entity, float value); // 0x822EF708, 480 bytes of params
bool Entity_SpawnMotionBlur(Entity* entity, float rate, float* time);                      // 0x823A5B18
void ModelNode_GetAngles(const ModelNode* point, const Matrix44* matrix, const EntityBones* bones,
                    float* out); // 0x821E13C8, out holds 3 angles
// The model nodes are ModelNode frames 0x44 bytes apart, each starting with its 16-bit id.
const ModelNode* avatar_FindModelNodeById(const Entity* entity, uint16_t id); // 0x822B0E08
bool avatar_FindNextModelNodeById(const Entity* entity, const ModelNode** cursor,
                                  uint16_t id); // 0x822B0E88
void ModelSphere_TransformPoint(const uint8_t* entry, const Matrix44* matrix, const EntityBones* bones,
                                const Vec4* point, Vec4* out); // 0x822DD730
float ModelSphere_GetCentreAndRadius(const uint8_t* entry, const Matrix44* matrix, const EntityBones* bones,
                          Vec4* out); // 0x822DD3A8
const uint8_t* Entity_FindNextModelSphere(const Entity* entity, uint32_t kinds, const uint8_t* after); // 0x82323E28
void Entity_GetNextModelSphere(Entity* entity, float* scale, Vec4* out, uint32_t kinds, const void** node); // 0x82323F90
void Entity_GetNextModelNode(Entity* entity, Vec4* out, float* angles, uint16_t id,
                                const void** node); // 0x82324058
void Entity_UpdateParentFrame(Entity* entity);     // 0x82208878
int32_t Entity_UpdateTransform(Entity* entity);  // 0x82217AC8
int32_t Entity_SetPositionAndRotation(Entity* entity, const Vec4& position, const Vec4& rotation); // 0x82217510
Vec4 Entity_GetColour(const Entity* entity); // 0x82219CA0, the Xbox writes it through its second argument
void Entity_GetWorldAngles(Entity* entity, float* out); // 0x82217FD0, out holds 3 angles
void Entity_GetLocalAngles(const Entity* entity, float* out);             // 0x82218508, out holds 3 angles
bool Entity_GetRootTranslation(const Entity* entity, Vec4* out);      // 0x82214528
bool Entity_GetRootTurn(const Entity* entity, float* out);                    // 0x82214750, out holds 3 angles
void Entity_SetAngles(Entity* entity, const float* angles, int32_t keepTransform); // 0x82224670
void Entity_StepAnimPlayer(Entity* entity); // 0x82218BA0, steps its AnimPlayer by frameTime
void Entity_PlaceByBase(Object* object);     // 0x82549510
// The actor of the world's list at 0x8B0 nearest to the entity, and how far it is; null without one.
Entity* World_GetNearestPlayerActor(struct GameWorld* world, Entity* entity, float* distance); // 0x821ECDE8
// Starts an actor's warp to the point, turned to the 3 angles; a null velocity stops it there.
void Entity_StartWarp(Entity* entity, const Vec4* point, const float* angles, const Vec4* velocity, int32_t retry,
                          int32_t effect); // 0x823D0C48
struct Profile;
void Entity_SetPlayer(Entity* entity, Profile* player); // 0x8227D818
void avatar_GetWorldBoxCorners(const Entity* entity, Vec4* out);      // 0x8221F138, out holds 8
void avatar_GetWorldAabb(const Entity* entity, Vec4* min, Vec4* max); // 0x8221F0B8
// The local box, scaled by modelScale * scaleZ; either output may be null.
void Entity_GetScaledLocalBox(const Entity* entity, Vec4* min, Vec4* max); // 0x822052E8

Vec4 Vector3_MoveAlongAngles(const Vec4& base, float a, float b, float distance); // 0x8221EEB8
void Camera_GetDirection(const Camera* camera, Vec4* out);                  // 0x8221E908
void Camera_GetRotation(const Camera* camera, Vec4* orientation);                    // 0x82261F10
void Quat_FromPitchYawRoll(Vec4* out, float pitch, float yaw, float roll); // 0x82249F50, unnormalised quaternion

bool LevelWater_GetHeight(LevelWater* water, const float* point, float* height, LevelWaterHit* hit,
                          int32_t ignoresWaves); // 0x8221D328
float LevelWaterBody_GetCurrentStrength(const LevelWaterBody* body); // 0x82388E40, the current's strength now
float LevelWaterBody_GetHeight(LevelWaterBody* body, float x, float y, float z, int32_t ignoresWaves); // 0x8221D050
bool LevelWaterBody_GetGridHeight(LevelWaterBody* body, int32_t cell, float* height, float x, float z, float u,
                                 float v, int32_t ignoresWaves);                                       // 0x82220538
bool LevelWaterBody_IsHole(const LevelWaterBody* body, float u, float v);              // 0x82389068
float LevelWaterBody_GetCurrentLift(const LevelWaterBody* body, float x, float z);             // 0x82388EE8
float LevelWaterBody_GetWaveLift(const LevelWaterBody* body, float x, float z, float u, float v); // 0x82225CE0
// The current's push at the point, up to the height when below it; zero outside it.
Vec4 LevelWaterBody_GetCurrentPush(const LevelWaterBody* body, const float* point, float height); // 0x822593E0
// LevelWater_GetHeight on the world's water; down gets -y and current the first body's push when the point is under it.
int32_t World_GetWaterAt(struct GameWorld* world, const Vec4* point, float* height, Vec4* down, Vec4* current,
                             LevelWaterHit* hit); // 0x821F4EF8
