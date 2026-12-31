#pragma once

#include <cstdint>
#include <set>

#include "assets/d3d_buffer.h"
#include "core/inline_array.h"
#include "core/math.h"

class AnimPlayer;
struct Effect;
struct ModelInstance;

struct EntityAnimSlots;

// Something attached to a model instance, 352 bytes on the Xbox.
struct ModelInstanceAttachment
{
    ModelInstance* instance;         // 0x00
    const Matrix44* firstFrame;      // 0x04, in the instance's frames
    const Matrix44* lastFrame;       // 0x08, the last of them
    const Matrix44* firstLocalFrame; // 0x0C, the same in its localFrames
    const Matrix44* lastLocalFrame;  // 0x10
    const Vec4* startCentre;         // 0x14, one of the instance's centres
    ModelInstanceAttachment** firstChild; // 0x18, in the instance's children, or null; ModelInstance_RemoveLights skips it while set
    ModelInstanceAttachment** lastChild;  // 0x1C, another, or null
    uint32_t flags; // 0x20, flags: 0x40000000 passes ModelAttachments_SetFullDetail on to instance
                    // 0x80000000 has StreamedTexture_GetWantedLevels place it at centre alone
    int32_t gridCell;  // 0x24, -1
    uint8_t unk28[8];
    Vec4 centre; // 0x30, the centre of the bufferLows and bufferHighs box ModelAttachment_GrowBounds last set
                // ModelAttachments_Update places instance there while firstChild is set.
    float childDistance; // 0x40
    int32_t unk44;       // 0x44, 1
    int32_t unk48;       // 0x48, 1
    uint8_t unk4C[4];
    Vec4 bufferCentres[2]; // 0x50, per frame buffer: the centre of that box
    float bufferRadii[2];  // 0x70, and half its diagonal
    uint8_t unk78[8];
    Vec4 bufferLows[2];  // 0x80, per frame buffer: addedLows grown by baseLow
    Vec4 bufferHighs[2]; // 0xA0, and addedHighs grown by baseHigh
    Vec4 baseLow;        // 0xC0
    Vec4 baseHigh;       // 0xD0
    Vec4 addedLows[2];   // 0xE0, per frame buffer: the low corner of the boxes added
    Vec4 addedHighs[2]; // 0x100, and the high corner
    Vec4 initialLow;    // 0x120, bufferLows[0] as ModelAttachments_ComputeBounds left it
    Vec4 initialHigh;   // 0x130, and bufferHighs[0]
    AnimPlayer* animPlayer;     // 0x140, owned and deleted with it
    EntityAnimSlots* animSlots; // 0x144, its animation slots, owned
    uint32_t holdsAnimation; // 0x148, set to hold the animation still
    void* graphTexture;      // 0x14C, an asset it holds: the texture its instance's graph takes
    const char* name;        // 0x150, its name
    uint8_t unk154[0xC];
};

// 0xD4 in a model instance: its effects. The unk fields get 0xD00DD00D once they're freed.
struct ModelInstanceEffects
{
    uint32_t unk00;
    uint32_t unk04;
    Effect** effects; // 0x08, the effect array
    uint32_t unk0C;
    uint32_t effectCount; // 0x10, its count
    uint32_t unk14;
};

using AssetId = uint32_t;

struct Entity;
struct TextureAsset;

// One of a streamed texture's users: an entity and the model texture index it binds it at.
struct StreamedTextureUser
{
    Entity* entity;        // 0x00
    uint16_t textureIndex; // 0x04
};

// One of StreamedTexture::attachmentUsers's entries, 8 bytes on the Xbox: an attachment using the texture.
struct StreamedTextureAttachmentUser
{
    ModelInstanceAttachment* attachment; // 0x00
    uint16_t textureIndex;               // 0x04, the model texture index
};

// StreamedTexture::flags's bits.
constexpr uint8_t kStreamedTextureMipsStale = 0x02;  // mipRecord needs copying from mipAsset again
constexpr uint8_t kStreamedTextureNoTop = 0x04;      // the top levels aren't wanted, or were requested once
constexpr uint8_t kStreamedTextureTopLoading = 0x08; // the top asset is loading
constexpr uint8_t kStreamedTextureWanted = 0x10;     // the top levels are wanted
constexpr uint8_t kStreamedTextureTopQueued = 0x20;  // on g_textureReleaseQueue, to have its top released
constexpr uint8_t kStreamedTextureNear = 0x40;       // StreamedTextures_UpdateByDistance found a camera near enough
constexpr uint8_t kStreamedTextureInCell = 0x80;     // in the world grid cell a viewport's camera is in

// A texture loaded as a "mip" asset with an optional "top" asset of its biggest levels, 76 bytes on the Xbox.
// Keyed in g_streamedTextures by nameId and made from g_streamedTexturePool's blocks.
struct StreamedTexture
{
    uint32_t nameId;             // 0x00, the id of its name without the suffix
    int32_t userCount;           // 0x04, the model textures using it
    TextureAsset* mipAsset;      // 0x08, the "mip" asset
    void* topAsset;              // 0x0C, the "top" asset while it's loaded
    TextureAsset* mipRecord;     // 0x10, a copy of mipAsset's record, bound while the top isn't
    TextureAsset* topRecord;     // 0x14, a copy of mipAsset's record that takes the top's levels once loaded
    uint32_t topId;              // 0x18, the "top" asset's id
    uint32_t mipId;              // 0x1C, the "mip" asset's id
    InlineArray entityUsers;     // 0x20, StreamedTextureUser entries
    InlineArray attachmentUsers; // 0x34, StreamedTextureAttachmentUser entries
    uint8_t lastWanted[2];       // 0x48, per viewport: g_gridCellToggles when that viewport's grid cell last wanted it
    uint8_t flags;               // 0x4A, kStreamedTexture bits
    uint8_t unk4B;
};

struct ModelAsset;

// What the render graph chunk's first word points at. Its pointers are the asset's 32-bit addresses.
struct RenderGraph
{
    uint8_t unk00[0xC];
    char version[0x10];   // 0x0C, the version, "26.09.07.0039"
    int32_t textureCount; // 0x1C, the texture count
    uint32_t properties;  // 0x20, the RenderGraphProperties
    uint8_t unk24[4];
    uint32_t objects; // 0x28, the RenderGraphObjects
    uint8_t unk2C[4];
    uint32_t objectBitsSize; // 0x30, the bytes of an instance's object bits
    uint8_t unk34[0x40];
    uint32_t hierarchy; // 0x74, the RenderGraphHierarchy an instance builds after its .data, or 0
    uint32_t unk78;     // 0x78, the size of an instance data's unk1C
    uint32_t textures;  // 0x7C, the textures: a TextureAsset address per texture, 0 for one bound by name
    uint8_t unk80[0x10];
    uint32_t worldViewRegister; // 0x90, the vertex constant the object matrix times the camera's goes in
    uint8_t unk94[0x40];
    uint32_t settingsVertexRegister; // 0xD4, the vertex constant the draw settings go in, 0xFFFF for none
    uint32_t settingsPixelRegister;  // 0xD8, the pixel constant, likewise
    uint32_t effects;                // 0xDC, the RenderGraphEffectsAsset, or 0
    uint8_t unkE0[0xC];
    uint32_t statePrograms;     // 0xEC, the state programs RenderGraph_Init resolves
    uint32_t sectionTemplate;   // 0xF0, the RenderGraphTemplate of an instance's sections
    uint32_t instanceWords;     // 0xF4, copied to an instance data's words
    uint32_t instanceWordCount; // 0xF8, their count
    uint32_t resources;         // 0xFC, the resources RenderGraph_Init builds
    uint32_t instanceResourcesOffset; // 0x100, where an instance's own RenderResources sit in its .data
    uint32_t skeleton;                // 0x104, the Skeleton
    uint32_t flags;                   // 0x108, flags: 8 has ModelObjectState_SelectLods pick the draw settings' passes
    uint8_t unk10C[4];
    uint32_t animProperties; // 0x110, the RenderGraphProperties of the parameters an anim player binds by name
    uint8_t unk114[0x2C];
    uint32_t lodListCount;  // 0x140, the ModelLodList count
    uint32_t lodLists;      // 0x144, the ModelLodList array
    uint32_t textureBounds; // 0x148, the ModelTextureBounds array, one per model texture
};
// 20 bytes each: a sphere a model texture covers, and the texel scale StreamedTexture_LevelsAtDistance takes.
struct ModelTextureBounds
{
    float centre[3];  // 0x00, the centre, in the model's space
    float radius;     // 0x0C, the radius
    float texelScale; // 0x10
};
// 20 bytes each: a list of ModelLodLevel, the levels picked by how far centre is from the camera.
struct ModelLodList
{
    uint32_t levelCount; // 0x00, the count
    uint32_t levels;     // 0x04, the array
    float centre[3];     // 0x08, the point measured, in the model's space
};
// 16 bytes each: a list of objects whose word at 0x08 is a bit index.
struct ModelLodLevel
{
    float startDistance;  // 0x00, the distance it starts at
    uint32_t objectBlend; // 0x04, the value its objects' bytes are blended from, 0 for none
    uint32_t objectCount; // 0x08, the count
    uint32_t objects;     // 0x0C, the object addresses
};

// A render graph instance's data: its copy of the graph's .data section, so every word is a 32-bit address.
struct RenderGraphInstanceData
{
    uint32_t textures;         // 0x00, a TextureAsset word per graph texture
    uint32_t hierarchy;        // 0x04, the RenderGraphHierarchy's block after the .data, or 0
    uint32_t objectBits[2];    // 0x08, per slot: a bit per graph object
    uint32_t objectBytes[2];   // 0x10, per slot: a byte per graph object
    uint32_t unk18;            // 0x18, a byte per object bit, zeroed
    uint32_t unk1C;            // 0x1C, the graph's unk78 bytes, set to 0xFF
    uint32_t gpuSection;       // 0x20, the .gpu section
    uint32_t gpuCachedSection; // 0x24, the .gpucached section
    uint32_t lastBones;        // 0x28, the bones AnimPlayer_ApplyToModel last wrote
    uint32_t words;            // 0x2C, the graph's instanceWords
    uint8_t unk30[0xC];
    uint32_t unk3C;             // 0x3C, cleared
    uint32_t lodLevels[2];      // 0x40, per slot: a word per ModelLodList, the level it's at
    uint32_t vertexBufferBlock; // 0x48, a block whose word at 0x38 RenderGraphInstanceData_SetMatrixBuffer sets to a vertex buffer for the draws
};
// One entry of ModelChunks::renderGraph per graph texture, 12 bytes on the Xbox.
struct ModelTextureBinding
{
    int32_t isMissing;                // 0x00, set when "missingTexture" stands in for it
    int32_t isTop;                    // 0x04, set for a "top" texture
    StreamedTexture* streamedTexture; // 0x08, for a "mip" or "top" texture
};

// What ModelInstance_Measure fills and InstanceMemory_Allocate allocates, 56 bytes on the Xbox.
struct ModelInstanceMemory
{
    uint8_t* cachedBlock;     // 0x00, the physical block, for .gpucached sections
    uint8_t* gpuBlock;        // 0x04, the write-combined physical block, for .gpu sections
    uint8_t* heapBlock;       // 0x08, the zeroed heap block
    uint8_t* cachedCursor;    // 0x0C, cachedBlock's next free byte
    uint8_t* gpuCursor;       // 0x10, gpuBlock's
    uint8_t* heapCursor;      // 0x14, heapBlock's
    uint32_t cachedSize;      // 0x18, cachedBlock's size
    uint32_t gpuSize;         // 0x1C, gpuBlock's size
    uint32_t heapSize;        // 0x20, heapBlock's size
    uint32_t cachedUsed;      // 0x24, the bytes taken from cachedBlock
    uint32_t gpuUsed;         // 0x28, from gpuBlock
    uint32_t heapUsed;        // 0x2C, from heapBlock
    uint32_t cachedAlignment; // 0x30, cachedBlock's alignment
    uint32_t gpuAlignment;    // 0x34, gpuBlock's alignment
};

// One membrane of a model instance, 96 bytes on the Xbox.
struct ModelMembrane
{
    Vec4 axes[3];          // 0x00, the rows ModelMembranes_ReconstructMatrices sends; w unread
    uint32_t firstVertex;  // 0x30
    uint32_t columns;      // 0x34
    uint32_t rows;         // 0x38
    float restAcross;      // 0x3C
    float restDown;        // 0x40
    float stretchedAcross; // 0x44
    float stretchedDown;   // 0x48
    float springStrength;           // 0x4C
    float damping;         // 0x50
    float maxPull;           // 0x54
    float shortestRest;    // 0x58
    uint8_t unk5C[4];
};
static_assert(sizeof(ModelMembrane) == 96);

// 0x1C in a model instance, 56 bytes on the Xbox; the GPU steps the membranes by memory export.
struct ModelMembranes
{
    D3DVertexBuffer* matrixBuffer;         // 0x00, the matrices ModelMembranes_ReconstructMatrices exports
    void* matrices;                        // 0x04, matrixBuffer's data
    uint32_t vertexCount;                  // 0x08, the vertex count
    uint32_t membraneCount;                // 0x0C, the membrane count; ModelMembranes_Update runs while set
    D3DVertexBuffer* restBuffer;           // 0x10, what the reconstruction reads as stream 0
    D3DVertexBuffer* simulationBuffers[3]; // 0x14, the two simulation buffers it swaps between, then a third
    void* simulationPoints[3];             // 0x20, what locking each of simulationBuffers returned
    uint32_t writtenBuffer;                // 0x2C, which of simulationBuffers the next step writes
    ModelMembrane* membranes;              // 0x30, membraneCount of them
    uint8_t hasStepped;                    // 0x34, set once stepped; then it's skipped when far from the camera
};

// What ModelMembranes_Update reads; script command 155 sets all three.
extern float g_membraneWindStrength;
extern float g_membraneWindJitter;
extern float g_membraneGravity;

// One player's source of wind for the membranes, which banjoactor_Step writes.
struct MembraneWindSource
{
    Vec4 position;  // 0x00, its position, w its strength
    Vec4 direction; // 0x10, its direction
};
// What ModelMembranes_Update and ModelMembranes_Simulate read beside g_membraneWindStrength to g_membraneGravity.
struct MembraneWind // 0x82D9BB90
{
    Vec4 direction;      // 0x00, the wind's direction: driftDirection swung a little to the side swingsOtherWay picks
    Vec4 driftDirection; // 0x10, the direction it drifts about, normalized
    float strength;      // 0x20, times g_membraneWindStrength, squared, is the wind's strength
    float gustPhase;     // 0x24, the gust phase
    float gustSize;      // 0x28, the gust size, 0.25 to 0.75
    float baseStrength;  // 0x2C, the strength gusts swing about, gustSize to 1
    MembraneWindSource sources[2]; // 0x30, one per player
    uint8_t swingsOtherWay; // 0x70, which side direction swings to; flips now and then
};
extern MembraneWind g_membraneWind;

// ModelMembranes_InitResources makes these and ModelMembranes_ReleaseResources frees them.
struct D3DVertexShader;
struct D3DPixelShader;
struct D3DTexture;
extern D3DVertexShader* g_membraneSimulationVertexShader; // "drawModelMembranesSimulationVertexShader"
extern D3DVertexShader* g_membraneMatrixVertexShader;     // "drawModelMembranesMatrixReconstructionVertexShader"
extern D3DPixelShader* g_membraneDummyPixelShader;        // "drawModelMembranesMemExportDummyPixelShader"
extern TextureAsset* g_membraneNoiseAsset;                // "fx2DNoiseTexture"
extern D3DTexture* g_membraneNoiseTexture;                // g_membraneNoiseAsset's D3D texture

// One bone of a skeleton, 52 bytes on the Xbox.
struct SkeletonBone
{
    float parentOffset[3]; // 0x00, its offset from its parent
    float position[3];     // 0x0C, its position
    float rotation[4];     // 0x18, its rotation, a quaternion
    uint16_t parent;       // 0x28, its parent, 0xFFFF for none
    uint16_t firstChild;   // 0x2A, its first child, 0xFFFF for none
    uint16_t nextSibling;  // 0x2C, its parent's next child, likewise
    uint8_t unk2E[2];
    uint16_t mirrorBone; // 0x30, the bone it mirrors to: 0xFFFF for none, 0xEEEE for itself
    uint8_t depth;       // 0x32, its depth
    uint8_t unk33;
};
struct Skeleton
{
    uint8_t unk00[0x1A];
    uint16_t boneCount;              // 0x1A, the bone count
    uint16_t floatChannelCount;      // 0x1C, the float channel count
    uint16_t extraChannelCount;      // 0x1E, the extra channel count
    uint32_t boneProperties;         // 0x20
    uint32_t floatChannelProperties; // 0x24, the float channels' RenderGraphProperties
    uint32_t extraChannelProperties; // 0x28, the extra channels' RenderGraphProperties
    uint32_t bones;                  // 0x2C, the bones, in the asset's 32-bit pointer form
};

// 0x8C in a model instance: 4-bit values, low nibble first, kept twice; ModelObjectValues_Set sets them.
struct ModelObjectValues
{
    uint8_t firstSlotValues[0x20];  // 0x00
    uint8_t secondSlotValues[0x20]; // 0x20, the copy
    int32_t firstSlotChanged;       // 0x40, set when firstSlotValues changes
    int32_t secondSlotChanged;      // 0x44, set when secondSlotValues changes
};

// A render graph's effect description; its words are the asset's 32-bit addresses.
struct RenderGraphEffectsAsset
{
    uint32_t usesFrameStrip; // 0x00, set when the emitters step through frames of a strip, which unscales their UVs
    float uvScale;           // 0x04, a scale on every emitter's UVs
    int32_t emitterCount;    // 0x08, the emitter count
    uint32_t emitterDescs;   // 0x0C, the RenderGraphEmitterDesc array
    int32_t colourCount;     // 0x10, the colour count
    uint32_t colourDescs;    // 0x14, the RenderGraphColorDesc array
};
struct RenderGraphColorDesc
{
    uint8_t unk00[0xC];
    uint32_t name;        // 0x0C, its name
    float startColour[4]; // 0x10, the red, green, blue and alpha its channels start at
};
// An emitter's description, 100 bytes; its words are the asset's 32-bit addresses.
struct RenderGraphEmitterDesc
{
    uint32_t unk00;
    uint32_t name; // 0x04, its name
    uint8_t unk08[0x10];
    uint32_t matrixOffsets;   // 0x18, where its matrix goes in the effects' outputBuffer, per target (int32s)
    uint32_t writtenOffsets;  // 0x1C, per target, a byte of outputBuffer set once it's written, or -1
    int32_t targetCount;      // 0x20, the target count
    uint32_t frameOffsets;    // 0x24, bytes of outputBuffer that take its frame
    int32_t frameOffsetCount; // 0x28, their count
    float speedU;             // 0x2C, the U speed a second
    float speedV;             // 0x30, the V speed
    int32_t turnsAboutCentre; // 0x34, set to turn about the UVs' centre
    float turnSpeedX;         // 0x38, the x turn's speed, degrees a second
    float turnSpeedY;         // 0x3C, the y turn's
    float uvTurnSpeed;        // 0x40, the UV turn's speed
    float scaleU;             // 0x44, the U scale
    float scaleV;             // 0x48, the V scale
    int32_t frameCount;       // 0x4C, the frame count
    float frameSpeed;         // 0x50, the frames' speed
    float frameWrap;          // 0x54, where the frame position wraps
    int32_t frameMode;        // 0x58, 2 runs the frames back and forth
    int32_t centresFrames;    // 0x5C, set when frames are centred: frameWrap is then their total
    int32_t firstFrame;       // 0x60, the first frame
};
static_assert(sizeof(RenderGraphEmitterDesc) == 100);

struct RenderGraphEffects;
struct RenderGraphEmitter;
using RenderGraphEmitterUpdate = void (*)(const RenderGraphEmitterDesc* desc, RenderGraphEffects* effects,
                                          RenderGraphEmitter* emitter, float dt, void* context);
using RenderGraphChannelRead = float (*)(const float* channel);

// One emitter of a RenderGraphEffects, 160 bytes on the Xbox; offsetUChannel to uvTurnChannel are the anim
// channels driving it.
struct RenderGraphEmitter
{
    Matrix44 uvTransform; // 0x00, its UV transform
    const RenderGraphEmitterDesc* desc; // 0x40, its description
    float offsetU;       // 0x44, the U offset, kept within 2
    float offsetV;       // 0x48, the V offset
    float framePosition; // 0x4C, the frame position
    float turnX;         // 0x50, a turn about x, degrees
    float turnY;         // 0x54, about y
    float uvTurn;        // 0x58, the UV turn, degrees
    void* updateContext; // 0x5C, what update is handed as its context
    RenderGraphEmitterUpdate update; // 0x60, its step; null for RenderGraphEmitter_Update
    int32_t frameDirection; // 0x64, the frames' direction, 1 or -1
    int32_t frame;          // 0x68, the frame
    int32_t frameMode;      // 0x6C, 2 runs the frames back and forth
    float frameSpeed;       // 0x70, the frames' speed
    const float* offsetUChannel; // 0x74, the U scroll
    const float* offsetVChannel; // 0x78, the V scroll
    const float* frameChannel;   // 0x7C, the frame position
    const float* turnXChannel;   // 0x80, the x turn
    const float* turnYChannel;   // 0x84, the y turn
    const float* uvTurnChannel;  // 0x88, the UV turn
    float speeds[3];             // 0x8C, U, V and turn speeds a second; a set one keeps its channel unbound
    uint8_t unk98[8];
};
// One colour of a RenderGraphEffects: its red, green, blue and alpha channels.
struct RenderGraphColor
{
    uint32_t desc;            // 0x00
    const float* channels[4]; // 0x04
};
struct RenderGraphEffects
{
    const RenderGraphEffectsAsset* asset; // 0x00
    uint8_t* targetTransforms;            // 0x04, when set, matrices each target's is put through, at the same offsets
    uint8_t* outputBuffer;                // 0x08, the buffer the emitters write
    RenderGraphEmitter* emitters;         // 0x0C
    RenderGraphColor* colours;            // 0x10
    RenderGraphChannelRead channelReaders[6]; // 0x14, read U, V, frame, UV, x and y turn channels in place of a load
};

void RenderGraphEffects_Update(RenderGraphEffects* effects, float dt); // 0x8221AD00
void RenderGraphEmitter_Update(const RenderGraphEmitterDesc* desc, RenderGraphEffects* effects,
                               RenderGraphEmitter* emitter, float dt); // 0x8221AF80
void RenderGraphEffects_BuildMatrixScaled(float u, float v, float w, float scaleU, float scaleV, float angle,
                                          int32_t halfU, int32_t halfV, Matrix44* out); // 0x82C4F430
// The emitters named so, up to max of them into out; returns how many there are.
int32_t RenderGraphEffects_FindEmitters(RenderGraphEffects* effects, const char* name, int32_t max,
                      RenderGraphEmitter** out);                       // 0x82BC49D8
void RenderGraphEmitter_SetUpdate(RenderGraphEmitter* emitter, RenderGraphEmitterUpdate update,
                                      void* context);                 // 0x82BC4A80, sets its step
void RenderGraphEmitter_SetFrame(RenderGraphEmitter* emitter, float frame); // 0x82BC4A90, centres the frame position on it
void RenderGraphEmitter_SetUSpeed(RenderGraphEmitter* emitter, float speed); // 0x82BC4B58
void RenderGraphEmitter_SetVSpeed(RenderGraphEmitter* emitter, float speed); // 0x82BC4B60
void RenderGraphEmitter_SetTurnSpeed(RenderGraphEmitter* emitter, float speed); // 0x82BC4B68
float RenderGraphEmitter_GetUSpeed(const RenderGraphEmitter* emitter);       // 0x82BC4B70
float RenderGraphEmitter_GetVSpeed(const RenderGraphEmitter* emitter);       // 0x82BC4B78
float RenderGraphEmitter_GetTurnSpeed(const RenderGraphEmitter* emitter);       // 0x82BC4B80

// What RenderGraphInstance_Create makes; offsets in comments are the Xbox's.
struct RenderGraphInstance
{
    const RenderGraph* graph;   // 0x00, the graph
    RenderGraphInstanceData* graphData; // 0x04
    uint32_t effectsAsset;              // 0x08
    RenderGraphEffects* effects; // 0x0C, the effects RenderGraphEffects_Update steps
    uint32_t objectFilters; // 0x10, the chunk's second word: an array of RenderGraphObjectFilter
    void* vertexData;       // 0x14, the model's vertex data chunk
    void* passes;           // 0x18, its chunk in slot 23
    uint32_t flags;         // 0x1C, flags: 0x20000000 tinted, 0x10000000 the tint's alpha isn't 1
    float tint[4];          // 0x20, the tint ModelInstance_SetTintColor sets
    float slotColourHsl[3][4];         // 0x30, per slot: hue, saturation, lightness twice
    float lastColour[4];               // 0x60, the last colour set: red, green, blue, blue
    float backgroundTint[4];           // 0x70, RenderGraphInstance_Create sets it to ones
    uint8_t ambientCoefficients[0xC0]; // 0x80
    Vec4 ambientRed[2];   // 0x140, with flags bit 0x40000000: pixel constants 35 and 36 in place of the world's
    Vec4 ambientGreen[2]; // 0x160, 37 and 38
    Vec4 ambientBlue[2];  // 0x180, 39 and 40
    Vec4 ambientRest;     // 0x1A0, 41
    float tintPulse;     // 0x1B0, set by ModelInstance_Update from the model instance's pulseStrength
    float overlayAmount; // 0x1B4, pixel constant 69 is built from it
    uint8_t unk1B8[4];
    int32_t passCount;                // 0x1BC, the draw settings' pass count; RenderGraphInstance_PickFurLayerCount sets it
    int32_t usesExtraTexture;         // 0x1C0, bool constant 4; while set extraTexture is bound to sampler 9
    D3DTexture* attachmentTexture;    // 0x1C4, that of the attachment that made the instance; bound to sampler 11
    D3DTexture* overlayTexture;       // 0x1C8, bound to sampler 11 after it
    D3DTexture* overlayNormalTexture; // 0x1CC, sampler 10's
    D3DTexture* extraTexture;         // 0x1D0, sampler 9's
    uint8_t unk1D4[0xC];
};
// The model's chunk in slot 23: its draw items in eight passes. Addresses are 32-bit ones.
struct RenderGraphPass
{
    uint32_t entries;    // 0x00, the RenderGraphDrawEntry array
    uint32_t entryCount; // 0x04, its count
};
struct RenderGraphPasses
{
    RenderGraphPass passes[8]; // 0x00
    uint32_t vertexStreams;   // 0x40, what the draw items bind: eight arrays, then their counts
    uint32_t extraStreams;    // 0x44
    uint32_t vertexShaders;   // 0x48
    uint32_t pixelShaders;    // 0x4C
    uint32_t blendColours;    // 0x50
    uint32_t shaderConstants; // 0x54
    uint32_t textures;        // 0x58
    uint32_t indexBuffers;    // 0x5C
    uint32_t vertexStreamCount;   // 0x60
    uint32_t extraStreamCount;    // 0x64
    uint32_t vertexShaderCount;   // 0x68
    uint32_t pixelShaderCount;    // 0x6C
    uint32_t blendColourCount;    // 0x70
    uint32_t shaderConstantCount; // 0x74
    uint32_t textureCount;        // 0x78
    uint32_t indexBufferCount;    // 0x7C
    uint32_t drawableMarker;  // 0x80, 7 for a graph that can be drawn
    uint32_t matricesPerDraw; // 0x84, the matrices one draw takes
};
// 16 bytes: draw items, drawn while the object bits the ids name are set.
struct RenderGraphDrawEntry
{
    uint32_t idCount;   // 0x00, the id count
    uint32_t ids;       // 0x04, the ids
    uint32_t itemCount; // 0x08, the item count
    uint32_t items;     // 0x0C, the RenderGraphDrawItem array
};
// 32 bytes: what one draw binds, each an address of what it binds.
struct RenderGraphDrawItem
{
    uint32_t vertexStream;    // 0x00, the vertex stream: a buffer and its stride
    uint32_t extraStreams;    // 0x04, the extra streams and their weights
    uint32_t vertexShader;    // 0x08, the vertex shader
    uint32_t pixelShader;     // 0x0C, the pixel shader
    uint32_t blendColour;     // 0x10, the blend colour
    uint32_t shaderConstants; // 0x14, the shader constants
    uint32_t textures;        // 0x18, the textures
    uint32_t indexBuffer;     // 0x1C, the index buffer and its count
};

// 68 bytes: which 4-bit values (of 32, bit i of testedValues picking value i) a graph object wants.
struct RenderGraphObjectFilter
{
    uint32_t testedValues;    // 0x00
    uint8_t wantedValues[64]; // 0x04
};

// The graph's object table, at RenderGraph::objects; objects are 80 bytes.
struct RenderGraphObjects
{
    uint32_t objectCount; // 0x00, the count
    uint32_t objects;     // 0x04, the objects
};
struct RenderGraphObject
{
    uint32_t path;     // 0x00, its name with its parents' before it
    uint32_t name;     // 0x04, its name
    uint32_t bitIndex; // 0x08
    uint8_t unk0C[0x40];
    uint8_t startsHidden; // 0x4C, set for an object whose bits start clear
    uint8_t unk4D[3];
};

constexpr int kModelLightSlot = 8; // chunk 37

// One of a model's lights, 0x5C bytes.
struct ModelLight
{
    uint32_t unk00;
    float position[3];  // 0x04, where it is
    float innerRadius;  // 0x10
    float radius;       // 0x14, its radius
    float colour[4];    // 0x18, its colour
    int32_t bone;       // 0x28, the bone it follows, -1 for none
    float direction[3]; // 0x2C, its direction
    float coneAngle;    // 0x38, its cone's angle; 0 for none
    uint32_t unk3C;
    int32_t changeKind;    // 0x40, how its colour changes, 0 for not at all
    float changePeriod;    // 0x44, how long a change takes; 1 s when not positive
    float changeColour[4]; // 0x48, the colour it changes to
    int32_t regionId;      // 0x58
};
static_assert(sizeof(ModelLight) == 0x5C);

// The light chunk: lightCount lights at the address lights.
struct ModelLights
{
    uint32_t lights;    // 0x00
    int32_t lightCount; // 0x04
};

// 0x13C in a model instance: a render graph instance and two 32-byte slots with a changed word each.
struct ModelObjectValueSlots
{
    uint8_t slotValues[2][0x20]; // 0x00
    uint32_t slotChanged[2];     // 0x40, set until ModelObjectState_UpdateShownObjects takes the slot's new values
};
// A model's chunk 0: grids of cells, each cell with an id holding a box.
struct ModelBoxCell
{
    uint32_t unk00;
    int32_t cellId; // 0x04, its id, -1 for an empty cell
    float low[3];   // 0x08, the box's low corner
    float high[3];  // 0x14, its high corner
};
struct ModelBoxGrid
{
    int32_t sizeX; // 0x00, the cells across
    int32_t sizeY; // 0x04, down
    int32_t sizeZ; // 0x08, deep
    uint8_t unk0C[0xC];
    uint32_t cells; // 0x18, the ModelBoxCell array
};
struct ModelBoxGrids
{
    uint8_t unk00[0x18];
    int32_t gridCount; // 0x18, the grid count
    uint32_t grids;    // 0x1C, the ModelBoxGrid array
};
// 64 bytes, one per cell with an id.
struct ModelBox
{
    Vec4 low;         // 0x00, the low corner, w 0
    Vec4 high;        // 0x10, the high corner
    Vec4 centre;      // 0x20, the centre
    float radius;     // 0x30, half the diagonal
    int32_t gridCell; // 0x34, -1
    int32_t cellId;   // 0x38, the cell's id
    uint8_t unk3C[4];
};
// A 16-byte header, then the boxes.
struct ModelBoxes
{
    uint32_t boxCount; // 0x00, the count
    ModelBox* boxes;   // 0x04
};
// One attachment of a model's chunk 12, 324 bytes; ids index the chunk's assetIds, -1 for none.
struct ModelAttachmentDesc
{
    int32_t modelIndex;     // 0x00, the model's id
    int32_t animationIndex; // 0x04, its animation's
    int32_t eventsIndex;    // 0x08, the animation's events'
    int32_t textureIndex;   // 0x0C, its texture's
    int32_t frameRange[2];  // 0x10, its first and last frames
    int32_t centreIndex;    // 0x18, its vector
    int32_t childRange[2];  // 0x1C, indices into the chunk's childIndices
    uint8_t unk24[8];
    float childDistance;     // 0x2C
    uint32_t flags;          // 0x30, flags 1 and 2; 2 is replaced by whether the model has boxes
    float animationStart;    // 0x34, where the animation starts when between 0 and 1
    uint32_t holdsAnimation; // 0x38, set to hold the animation still
    char name[0x108]; // 0x3C, its name
};
// A model's chunk 12: what its instances attach. Addresses are Caff ones.
struct ModelAttachmentsChunk
{
    uint32_t assetIdCount;    // 0x00, the asset ids
    int32_t attachmentCount;  // 0x04, the attachments
    int32_t frameCount;       // 0x08, the frames
    int32_t centreCount;      // 0x0C, the vectors
    int32_t childCount;       // 0x10, childIndices's count
    int32_t steppedCount;     // 0x14, steppedIndices's count
    uint32_t assetIds;        // 0x18, the AssetId array
    uint32_t attachmentDescs; // 0x1C, the ModelAttachmentDesc array
    uint32_t frames;          // 0x20, the frames, a Matrix44 each
    uint32_t centres;         // 0x24, the vectors, three floats each
    uint32_t childIndices;    // 0x28, attachment indices
    uint32_t steppedIndices;  // 0x2C, the attachment indices ModelAttachments_Update steps
};
// One effect of a model's chunk 32, 328 bytes.
struct ModelEffectDesc
{
    char name[0x80];       // 0x00, its name; the effect takes what follows the last '|' and any "EFFECT_"
    AssetId effectId;      // 0x80, the effect's asset
    char effectType[0x80]; // 0x84, an effect type's name, or empty for the asset
    float axis[3];         // 0x104, the axis it's turned about
    float angle;           // 0x110, the angle
    float position[3];     // 0x114, its position
    float extents[3];       // 0x120
    uint32_t bone;         // 0x12C
    uint8_t arcsInBursts;  // 0x130, an electric bolt arcs in bursts when set
    uint8_t startsShown;   // 0x131, what the effect's isActive gets
    uint8_t unk132[2];
    uint32_t boltIndex;   // 0x134, the spawn block's boltIndex: which of the model's electric bolts an end belongs to
    uint32_t boltColour;  // 0x138, the spawn block's boltColour: an electric bolt's colour
    uint8_t hasFuelShape; // 0x13C, set when fuelRingCount and fuelBulge apply
    uint8_t unk13D[3];
    uint32_t fuelRingCount; // 0x140
    float fuelBulge;        // 0x144
};
static_assert(sizeof(ModelEffectDesc) == 0x148);
struct ModelEffectsChunk
{
    uint32_t entryCount;          // 0x00, the count
    ModelEffectDesc entries[1]; // 0x04
};
struct ModelObjectState
{
    const ModelBoxGrids* boxGrids;        // 0x00
    RenderGraphInstance* renderGraph;   // 0x04
    ModelObjectValueSlots* objectValues; // 0x08
    ModelBoxes* boxes;                  // 0x0C, what ModelBones_Init builds from boxGrids
};

// Offsets in comments are the Xbox's; only the fields decompiled code touches.
struct ModelInstance
{
    ModelAsset* asset;   // 0x00, the model asset
    uint8_t needsUpdate; // 0x04
    uint8_t tintPulses; // 0x05, the cutscene tint events clear it
    uint8_t unk06[2];
    RenderGraphInstance* renderGraph; // 0x08
    void* boneSlots[4];       // 0x0C, the bone slots entities pick by their world's frameIndex
    ModelMembranes membranes; // 0x1C
    ModelInstanceAttachment* attachments; // 0x54
    int32_t attachmentCount;              // 0x58, the attachment count
    Matrix44* frames;      // 0x5C, the frames ModelAttachments_Reset places
    Matrix44* localFrames; // 0x60, the same frames in the instance's own space
    int32_t frameCount;    // 0x64, how many frames frames and localFrames hold
    Vec4* centres;         // 0x68, the attachments' vectors, w 0
    int32_t centreCount;   // 0x6C, their count
    ModelInstanceAttachment** children;           // 0x70, attachments by the model's chunk 12 list, or null
    int32_t childCount;                           // 0x74, their count
    ModelInstanceAttachment** steppedAttachments; // 0x78, the attachments ModelAttachments_Update steps
    int32_t steppedCount;                         // 0x7C, their count
    void* attachmentHeapBlock;   // 0x80, a heap block
    void* attachmentCachedBlock; // 0x84, a physical block
    void* attachmentGpuBlock;    // 0x88, a physical block
    ModelObjectValues objectValues; // 0x8C
    ModelInstanceEffects effects;  // 0xD4
    uint8_t sphereMasks[0x18];     // 0xEC
    uint8_t unk104[4];
    uint8_t unk108[0x34];
    ModelObjectState objectState; // 0x13C
    int32_t lightCount;    // 0x14C, how many handles lightHandles holds
    int32_t* lightHandles; // 0x150, handles of the world environment's entries
    float pulseStrength;      // 0x154, the pulse's strength; 0 for a steady tint
    float pulsePosition;      // 0x158, where the pulse is, in turns
    int32_t isPulsing;        // 0x15C, while clear the tint is steady
    float pulsePeriod;        // 0x160, the seconds a pulse takes
    int32_t pulseUpdatesLeft; // 0x164, the updates left, counting down while positive; at 0 the pulse is cleared
    void* ownHeapBlock;   // 0x168, a heap block
    void* ownCachedBlock; // 0x16C, a physical block
    void* ownGpuBlock;    // 0x170, a physical block
    AssetId assetId; // 0x174, the id it was made from
};

void ModelInstance_SetGlow(ModelInstance* instance, float strength, float seconds, int32_t once,
                           int32_t pulse); // 0x822E2B18
void RenderGraphInstance_SetTint(RenderGraphInstance* instance, int32_t slot, float r, float g,
                                 float b); // 0x823771C8
void ColorRGB_ScaleHSVValue(float* rgb, float scale); // 0x82377848
void DelayedRelease_Free(ModelInstance* instance); // 0x822E23A0
void DelayedRelease_Schedule(ModelInstance* instance); // 0x822E2588
void ModelObjectState_UpdateShownObjects(ModelObjectState* block, int32_t slot); // 0x822E8338, once the slot's values changed
// Picks the graph's levels and draw settings' passes for the slot by the depth of its points through the matrices.
void ModelObjectState_SelectLods(ModelObjectState* block, int32_t slot, const Matrix44* matrix, const Matrix44* matrix2,
                        float scale, uint32_t lowest, uint32_t highest); // 0x822E82C0
void RenderGraphInstance_SelectLods(RenderGraphInstance* instance, int32_t slot, const Matrix44* matrix,
                             const Matrix44* matrix2, float scale, uint32_t lowest, uint32_t highest); // 0x82377D48
bool RenderGraphInstanceData_SelectLods(const RenderGraph* graph, RenderGraphInstanceData* data, const Matrix44* matrix,
                                 const Matrix44* matrix2, uint32_t lowest, uint32_t highest, int32_t slot, float scale,
                                 float bias); // 0x82BC3F98, true when a level changed
void RenderGraphInstanceData_SetLodLevel(const RenderGraph* graph, RenderGraphInstanceData* data, uint32_t index,
                                        uint32_t level, int32_t slot); // 0x82BC3D40
void RenderGraphInstanceData_SetLodBlend(const RenderGraph* graph, RenderGraphInstanceData* data, uint32_t index,
                                        uint32_t level, float blend, int32_t slot); // 0x82BC3E50
void RenderGraphInstance_PickFurLayerCount(RenderGraphInstance* instance, const Matrix44* matrix, const Matrix44* matrix2,
                                 float scale); // 0x82377DC0
uint32_t RenderGraph_GetFlags(const RenderGraph* graph); // 0x82263410
void Matrix_TransformPoint(const Matrix44* matrix, const float* point, float* out); // 0x829FB598
float Vector3_Length(const float* v); // 0x829FBB18, the length of v's first three
void RenderGraphInstanceData_ResetLods(const RenderGraph* graph, RenderGraphInstanceData* data,
                                       int32_t slot); // 0x82BC3C08
void RenderGraphInstance_FilterObjects(RenderGraphInstance* instance, const uint8_t* values, int32_t slot); // 0x823770C8
void RenderGraphInstanceData_SetObjectShown(const RenderGraphObject* object, bool set, RenderGraphInstanceData* data,
                              int32_t slot); // 0x82BC3BE8
void ModelMembranes_FreeBuffers(ModelMembranes* membranes); // 0x822E5E08
void ModelMembranes_InitResources();                          // 0x822E5F88
void ModelMembranes_ReleaseResources();                       // 0x822E60E0
void ModelMembranes_Simulate(ModelMembranes* membranes, const Vec4* winds, uint32_t from, uint32_t to,
                             Vec4 force); // 0x822E6290
void ModelMembranes_ReconstructMatrices(ModelMembranes* membranes, uint32_t index); // 0x822E6618
void ModelMembranes_Update(ModelMembranes* membranes, const Matrix44* transform);    // 0x82243370
void InstanceMemory_Allocate(ModelInstanceMemory* memory); // 0x82332FA8
struct EntityBones;
void DynamicBuffer_Reset(EntityBones* bones); // 0x82282E18
void ModelInstance_InitDynamicBuffers(void** buffers, uint32_t boneCount,
                                      ModelInstanceMemory* memory); // 0x822E6820, the instance's boneSlots
uint32_t ModelBones_Size(const ModelBoxGrids* chunk);                // 0x822E83A8
void ModelBones_Init(ModelObjectState* block, ModelBoxes* boxes); // 0x822E8468
extern AssetId g_trophyHouseModel; // aid_model_..._showdowntown_..._trophyhouse
extern AssetId g_goldTtHouseModel; // aid_model_banjoxdlc_..._goldtthouse, which stands in for it
struct GameWorld;
const ModelEffectDesc* ModelInstance_FindNamedPoint(const ModelInstance* instance, const GameWorld* world,
                                                      const char* name, const Matrix44* transform, Vec4* position,
                                                      Vec4* direction,
                                                      const ModelEffectDesc* after); // 0x822E2B80
void ModelAttachments_Measure(ModelAsset* asset, ModelInstanceMemory* memory, uint8_t freeWhenUnused); // 0x822E6950
void ModelAttachments_InitAttachment(ModelInstance* instance, ModelInstanceAttachment* attachment,
                                     const AssetId* ids, const ModelAttachmentDesc* desc,
                                     ModelInstanceMemory* memory, uint8_t freeWhenUnused,
                                     GameWorld* world); // 0x822E7EA8, the Xbox takes the instance's 0x54
void ModelAttachments_Init(ModelInstance* instance, ModelInstanceMemory* memory, uint8_t freeWhenUnused,
                           GameWorld* world); // 0x822E6AF8, takes the instance's 0x54 on the Xbox
void ModelAttachments_TransformCentres(ModelInstance* instance, const Matrix44* matrix); // 0x822E7848, takes its 0x54 on the Xbox
void ModelAttachments_ComputeBounds(ModelInstance* instance);                         // 0x822E7910, takes its 0x54 on the Xbox
struct GameWorld;
// The world gives the effect manager the instance's effects come from; null for the current world's.
ModelInstance* ModelInstance_Create(const AssetId* id, uint8_t freeWhenUnused, ModelInstanceMemory* memory,
                                    GameWorld* world); // 0x822E2240
void ModelInstance_Measure(const AssetId* id, uint8_t freeWhenUnused, ModelInstanceMemory* memory); // 0x822E20B0
// The distances the levels of the graph's first list start at, up to max of them; returns how many.
uint32_t RenderGraph_GetLodDistances(const RenderGraph* graph, float* out, uint32_t max); // 0x82BC3F38
ModelInstance* ModelInstance_Construct(void* asset, const AssetId* id, ModelInstanceMemory* memory,
                                       int32_t ownsMemory, uint8_t freeWhenUnused,
                                       GameWorld* world); // 0x822E2F90
ModelInstance* ModelInstance_CreateFromAsset(void* asset, const AssetId* id); // 0x822E22F0
struct EffectManager;
Effect** ModelInstance_CreateEffects(EffectManager* manager, const ModelEffectsChunk* chunk, uint32_t* count,
                                     void** bones, ModelInstance* instance, float time); // 0x82317CD0
void ModelMembranes_CreateBuffers(ModelMembranes* membranes, const ModelInstance* instance); // 0x822E56C0
AnimPlayer* AnimPlayer_Create(ModelInstance* instance);          // 0x822E2EF8
void ModelAsset_DisableTopMips(ModelAsset* model);          // 0x822D9798
extern std::set<ModelAsset*> g_modelsWithoutMips; // the models whose streamed textures' mips were released
void ModelInstance_CollectModels(const ModelInstance* instance, std::set<ModelAsset*>* models); // 0x822E35B0
void ModelInstance_ReleaseStreamedTextures(const ModelInstance* instance);   // 0x822E36B8
void ModelInstance_ReacquireStreamedTextures(const ModelInstance* instance); // 0x822E38F0
void StreamedTexture_QueueTopRelease(StreamedTexture* texture);          // 0x822DADE0
void Skeleton_GetBone(Skeleton* skeleton, int32_t index, SkeletonBone** out); // 0x82211F58
uint16_t Skeleton_GetBoneCount(const Skeleton* skeleton);                     // 0x82211FD8
void ModelInstance_GetBoneArray(const RenderGraph* graph, SkeletonBone** out); // 0x82211F70
bool RenderGraph_HasSkeleton(const RenderGraph* graph);                // 0x82211FE0
void ModelLights_SetTransform(ModelInstanceEffects* effects, const Matrix44* transform); // 0x822E5620
void ModelInstance_SetTintColor(ModelInstance* instance, const float* color); // 0x822E2630, four floats
ModelInstanceAttachment* ModelAttachments_FindByName(ModelInstance* instance,
                                                     const char* name); // 0x822E6FE0, takes its 0x54 on the Xbox
void ModelAttachments_SetFullDetail(ModelInstance* instance, int32_t on); // 0x822E70A8, takes its 0x54 on the Xbox
void Matrix44_TransformAabb(const Matrix44& m, const Vec4& min, const Vec4& max, Vec4* outMin,
                        Vec4* outMax); // 0x82244020
void ModelAttachment_GrowBounds(ModelInstanceAttachment* attachment, int32_t buffer, const Vec4& min,
                          const Vec4& max); // 0x82217040
void ModelAttachments_Reset(ModelInstance* instance, const Matrix44* parent, bool bounds,
                            int32_t buffer); // 0x822E73E8, takes its 0x54 on the Xbox
void ModelAttachments_PlaceFrame(ModelInstance* instance, const Matrix44* matrix, int32_t index, const Matrix44* extra,
                                int32_t buffer); // 0x822E7640, takes its 0x54 on the Xbox
void ModelInstance_Update(ModelInstance* instance, const Matrix44* transform, int32_t buffer, float dt); // 0x82219790
void ModelAttachments_Update(ModelInstance* instance, const Matrix44* transform, int32_t buffer,
                             float dt); // 0x822198D0, takes its 0x54 on the Xbox
struct GameWorld;
void ModelInstance_RemoveLights(ModelInstance* instance, GameWorld* world); // 0x822E2780
void ModelInstance_AddLights(ModelInstance* instance, GameWorld* world); // 0x822E32A0
struct WorldEnvironment;
void ModelInstance_PlaceLights(ModelInstance* instance, WorldEnvironment* environment, const Matrix44& transform,
                            int32_t attachments); // 0x822E2888
Effect* LocatorList_FindByName(const ModelInstanceEffects* effects, const char* name); // 0x822129C0
Effect* LocatorList_FindNextByName(const ModelInstanceEffects* effects, const char* name,
                                   const Effect* after); // 0x82227640
class EffectInstance;
EffectInstance* LocatorList_FindInstanceByName(const ModelInstanceEffects* effects, const char* name); // 0x82235610, the first's
