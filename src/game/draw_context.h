#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"

struct D3DDevice;
struct D3DTexture;
class OcclusionView;
struct OccluderDraw;

// 96 bytes. DrawSettings_Init's defaults; 0x28 and 0x2C are left as they are.
struct DrawSettings
{
    uint32_t scalesPass; // 0x00
    int32_t passCount;   // 0x04, the passes Group821DFFF0_82376368 draws
    uint32_t pass;       // 0x08, the pass, 255 for none
    float unk0C;
    float passSpread; // 0x10
    uint32_t unk14;
    float unk18;
    float unk1C;
    float unk20;
    float unk24;
    float unk28;
    float unk2C;
    float passOffset;    // 0x30, vertex constants from here: three from the graph's settingsVertexRegister
    float unk34;
    float unk38;
    float unk3C;
    float unk40[4]; // 0x40, unk18 to unk24
    float unk50;    // 0x50, unk0C
    float unk54;    // 0x54, 1 - unk28
    float unk58;
    float unk5C;    // 0x5C, unk2C
    float passPart; // the port's: how far the draw is from the pass before to this one, 1 unless one is drawn in parts
};

// 43152 bytes on the Xbox, 16-byte aligned; offsets in comments are the Xbox's.
struct DrawContext
{
    D3DDevice* device;
    uint8_t unk04[0xC];
    uint32_t unk10;  // 0x10, cleared before each pass
    // 0x14 to 0x28: what a draw item last bound, as its 32-bit addresses; cleared before each pass.
    uint32_t boundStreamSet;    // 0x14, the stream set
    uint32_t boundVertexShader; // 0x18, the vertex shader
    uint32_t boundPixelShader;  // 0x1C, the pixel shader
    uint32_t boundBlendColour;  // 0x20, the blend colour
    uint32_t boundConstantSet;  // 0x24, the constant set
    uint32_t boundTextureSet;   // 0x28, the texture set
    int32_t boundMatrix;        // 0x2C, the matrix in vertex constants 120 on, -1 for none
    int32_t needsId;            // 0x30, set to draw only the entries that list requiredId
    int32_t requiredId;         // 0x34
    int32_t batchesMatrices;    // 0x38, set while matrices are drawn matricesPerDraw at a time
    int32_t matrixCount;        // 0x3C, the matrix count
    int32_t matricesPerDraw;    // 0x40, the matrices a draw takes
    int32_t fullDrawCount;      // 0x44, the full draws
    int32_t leftoverMatrices;   // 0x48, the matrices left over
    uint8_t unk4C[4];
    Matrix44 matrices[512]; // 0x50, transposed while batchesMatrices is set; it runs up to vertexConstantCache
    float vertexConstantCache[256][4]; // 0x8050, the vertex constants last set;
                           // Render_InvalidateShaderConstantCaches fills it with 0xFF
    float pixelConstantCache[256][4]; // 0x9050, the pixel constants, likewise
    int32_t boolConstantCache[256];   // 0xA050, the bool constants, filled with 0xFE
    DrawSettings settings; // 0xA450
    Vec4 shadowConstants; // 0xA4B0, pixel constant 46; DrawContext_Create sets x to 0.0002
    Vec4 cascadeStarts;   // 0xA4C0, pixel constant 47
    D3DTexture* shadowMaps[3]; // 0xA4D0, the textures for samplers 13 to 15
    D3DTexture* rotationNoise; // 0xA4DC, sampler 12's
    Matrix44 view;                     // 0xA4E0, the matrix Common_util_82200498 sets
    Matrix44 inverseViewTransposed;    // 0xA520, view's inverse, transposed
    Matrix44 projection;               // 0xA560, the matrix Common_util_82239C18 sets
    Matrix44 viewTransposed;           // 0xA5A0, view transposed
    Matrix44 viewProjection;           // 0xA5E0, view times projection
    Matrix44 viewProjectionTransposed; // 0xA620, view times projection, transposed
    Vec4 eye;                          // 0xA660, the inverse's row 3
    Vec4 viewDirection;                // 0xA670, the inverse's row 2, negated
    Matrix44 cascadeMatrices[3]; // 0xA680, transposed into vertex constants 60, 64 and 68
    uint8_t unkA740[4];
    int32_t usesOwnLights; // 0xA744, Class82159308_util_823743A0 sets it and the blocks after it
    uint8_t unkA748[8];
    Vec4 viewLightDirection;    // 0xA750
    Vec4 lightDirection;        // 0xA760
    Vec4 lightColour;           // 0xA770
    Vec4 secondLightDirection;  // 0xA780
    Vec4 secondLightColour;     // 0xA790
    uint8_t ambientRed[0x20];   // 0xA7A0
    uint8_t ambientGreen[0x20]; // 0xA7C0
    uint8_t ambientBlue[0x20];  // 0xA7E0
    uint8_t ambientRest[0x10];  // 0xA800
    uint8_t unkA810[0x10];
    Vec4 ambientColour; // 0xA820, TightropeEffect hands it to vertex constant 6
    Vec4 sineWaves;     // 0xA830, vertex constant 34
    Vec4 fadePoint;     // 0xA840, the point HologramEffect fades near and in line with
    uint32_t unkA850;       // 0xA850, a colour
    uint32_t unkA854;       // 0xA854
    int32_t objectBitsSlot; // 0xA858, the slot of the graph's object bits a draw tests
    float time;           // 0xA85C, a time Common_util_helper_82375638 and 82374E48 scale
    float animationSpeed; // 0xA860
    float unkA864;        // 0xA864
    float unkA868;        // 0xA868
    float nearPlane;      // 0xA86C, the near distance
    float farPlane;       // 0xA870, the far distance
    float aspect;         // 0xA874, the aspect: the half width over the half height
    float fieldOfView;    // 0xA878, the vertical field of view, in degrees
    uint32_t indicesDrawn;       // 0xA87C, the indices drawn, times the matrices
    uint32_t drawCallCount;      // 0xA880, the draw calls
    uint32_t filtersAnisotropic; // 0xA884, samplers 0 to 15 filter with 4 when set, else 1
    uint8_t unkA888[0xA890 - 0xA888];
    const OcclusionView* occlusion;       // port only: what models may be hidden by, or null
    std::vector<OccluderDraw>* occluders; // port only: where solid models are noted as what hides others, or null
};

// A texture asset (TextureAsset in game/asset_handlers.h), or "texture": the record Render_CreateDefaultTexture makes
// for its cube texture. Offsets are the Xbox's.
struct TextureRecord
{
    char name[8];
    uint8_t unk08[0x10];
    uint32_t format; // 0x18
    uint32_t kind;   // 0x1C
    uint32_t unk20;
    uint16_t width;  // 0x24
    uint16_t height; // 0x26
    uint32_t baseData; // 0x28, from XGGetTextureLayout
    uint32_t mipData;  // 0x2C, from XGGetTextureLayout
    uint8_t levelCount; // 0x30
    // 0x34, the address of its texture, or for kind 4 of a list of them; the Xbox allocates 52 bytes for the made one
    // and writes this past the end.
    uint32_t texture;
};
static_assert(offsetof(TextureRecord, texture) == 0x34);

extern D3DTexture* g_sharedEnvMapTexture;     // a 128x128 cube texture with one level
extern TextureRecord* g_sharedEnvMap;
extern int32_t dword_82E19974;      // set to -1 when the first model takes g_sharedEnvMap as its "EnvMapShared"
extern int32_t g_sharedEnvMapUsers; // how many model textures hold g_sharedEnvMap as "EnvMapShared"
extern void* g_heldAssets[6];       // assets Game_RenderFrame releases once g_heldAssetFrames runs out
extern int32_t g_heldAssetFrames;   // frames left before they're released

uint16_t GetU16_24(const TextureRecord* texture);     // 0x82BC64E8, the width
uint16_t GetU16_26(const TextureRecord* texture);     // 0x82BC64F0, the height
void StatusDial_util_82BC5998(const TextureRecord* texture, uint32_t* format); // 0x82BC5998
void Common_util_821EC7E8(const TextureRecord* texture, uint32_t sampler); // 0x821EC7E8
void DrawSettings_Init(DrawSettings* settings);       // 0x82BC6B00
void Render_CreateDefaultTexture();                   // 0x82373AA8
// Six texture ids drawn into the faces of g_sharedEnvMapTexture, the cube texture.
void World_util_82373BE0(const uint32_t* ids);        // 0x82373BE0
DrawContext* DrawContext_Create(D3DDevice* device);    // 0x82373E00
void Common_util_82200498(DrawContext* context, const Matrix44* matrix); // 0x82200498
void Class82159308_util_823743A0(DrawContext* context, int32_t usesOwnLights, const Vec4* viewLightDirection, const Vec4* lightDirection,
                                 const Vec4* lightColour, const Vec4* secondLightDirection, const Vec4* secondLightColour, const void* ambientRed,
                                 const void* ambientGreen, const void* ambientBlue, const Vec4* ambientRest); // 0x823743A0
// Hands 823743A0 fixed vectors and a dim grey hemisphere light's spherical harmonics; a null lightDirection means
// (-1, 0.4, 0.7, 0).
void Class82159308_util_824A0F50(DrawContext* context, const Vec4* lightDirection); // 0x824A0F50
void Common_util_82374570(DrawContext* context, const Matrix44* matrix);                // 0x82374570
void Common_util_82239C18(DrawContext* context, const Matrix44* matrix); // 0x82239C18
// Sets the device state for the mode's draws; mode 8 binds the viewport's copy of the screen to sampler 9.
struct D3DViewport;
void Common_util_82373EB8(const D3DViewport* viewport, DrawContext* context, int32_t mode); // 0x82373EB8
void Group823744C0(DrawContext* context, float time);                                       // 0x823744C0
void Group82374858(DrawContext* context, const Vec4& point, float speed, float size);       // 0x82374858
void Common_util_helper_82374B18(DrawContext* context);                                     // 0x82374B18
void Common_util_helper_82374C90(DrawContext* context, int32_t mode);                       // 0x82374C90
void Common_util_helper_82374E48(const D3DViewport* viewport, DrawContext* context,
                                 int32_t mode);                                             // 0x82374E48
void Common_util_helper_82375518(DrawContext* context, int32_t mode);                       // 0x82375518
void Common_util_helper_823776A0(D3DDevice* device);                                        // 0x823776A0
void Common_util_helper_82375638(DrawContext* context);                                     // 0x82375638
void Render_InvalidateShaderConstantCaches(DrawContext* context);                           // 0x82376DC8

// Drawing a model instance's render graph.
struct ModelInstance;
struct RenderFrameMessage;
struct RenderGraphInstance;
struct RenderGraphDrawEntry;
struct RenderGraphDrawItem;
struct ModelAsset_10_54;
struct RenderGraphInstanceData;
void Common_util_822E4EE0(ModelInstance* model, const RenderFrameMessage* message, const Matrix44* matrices,
                          int32_t count, int32_t needsId, int32_t requiredId);             // 0x822E4EE0
void Group821DFFF0_822E4F98(ModelInstance* model, const RenderFrameMessage* message, const Matrix44* matrices,
                            const Vec4* colour, int32_t count, int32_t needsId, int32_t requiredId); // 0x822E4F98
void Group82BC3470(RenderGraphInstanceData* data, uint32_t buffer);              // 0x82BC3470
// The Xbox passes &model->attachments, of which it reads steppedAttachments and steppedCount.
void Group821DFFF0_822E7150(const ModelInstance* model, const RenderFrameMessage* message); // 0x822E7150
void Group821DFFF0_82373F70(DrawContext* context, RenderGraphInstance* graph, int32_t mode, const Matrix44* matrices,
                            int32_t count, int32_t needsId, int32_t requiredId, uint32_t flags, float value,
                            Vec4 colour);                                        // 0x82373F70
void Group821DFFF0_82375F98(DrawContext* context, const RenderGraphInstance* graph, const Matrix44* matrices,
                            int32_t count);                                      // 0x82375F98
void Group821DFFF0_82376E30(DrawContext* context, uint32_t reg, const float* data); // 0x82376E30
void Render_SetPixelShaderConstantsCached(DrawContext* context, uint32_t reg, const float* data,
                                          uint32_t count);                       // 0x82376ED8
bool Group821DFFF0_82333758(const void* a, const void* b, uint32_t size);        // 0x82333758, a memcmp
void Group821DFFF0(DrawContext* context, const Vec4* ambientRed, const Vec4* ambientGreen, const Vec4* ambientBlue,
                   const Vec4* ambientRest);                                            // 0x8226AB28
void Group821DFFF0_82375CE0(DrawContext* context, const RenderGraphInstance* graph, int32_t mode, int32_t flag,
                            float value, int32_t tinted);                        // 0x82375CE0
void Group821DFFF0_82375928(DrawContext* context, int32_t mode, int32_t flag, float value, int32_t tinted,
                            bool translucent);                                   // 0x82375928
void Group821DFFF0_82375C38(DrawContext* context, const RenderGraphInstance* graph); // 0x82375C38
void Group821DFFF0_82375768(DrawContext* context, const RenderGraphInstance* graph, const Matrix44* matrices,
                            int32_t index);                                      // 0x82375768
void Group821DFFF0_82376128(DrawContext* context, const RenderGraphInstance* graph, int32_t mode, int32_t flag10,
                            int32_t flag1);                                      // 0x82376128
void Group821DFFF0_82374A08(DrawContext* context, int32_t flag);                 // 0x82374A08
void DataRef_helper_82374958(DrawContext* context); // 0x82374958, sets vertex constant 24
void DataRef_helper_82374AC8(DrawContext* context); // 0x82374AC8, undoes 82374A08
void Group821DFFF0_82375E98(DrawContext* context);                               // 0x82375E98
void Group821DFFF0_82375EE8(DrawContext* context);                               // 0x82375EE8
void Group821DFFF0_82375F28(DrawContext* context);                               // 0x82375F28
void Group821DFFF0_82376300(DrawContext* context, const RenderGraphInstance* graph, int32_t pass); // 0x82376300
void Group821DFFF0_82376368(DrawContext* context, const RenderGraphInstance* graph); // 0x82376368
void Group821DFFF0_82376450(DrawContext* context, const RenderGraphInstance* graph, int32_t pass); // 0x82376450
bool Group821DFFF0_82376510(const DrawContext* context, const RenderGraphInstance* graph,
                            const RenderGraphDrawEntry* entry);                  // 0x82376510
void Group821DFFF0_82376630(DrawContext* context, const RenderGraphInstance* graph, const RenderGraphDrawItem* item,
                            int32_t pass);                                       // 0x82376630
void Group821DFFF0_82376768(DrawContext* context, const RenderGraphInstance* graph, uint32_t set); // 0x82376768
void Group821DFFF0_82376878(DrawContext* context, const RenderGraphInstance* graph, uint32_t set); // 0x82376878
void Group821DFFF0_823769E8(DrawContext* context, const RenderGraphInstance* graph, uint32_t set); // 0x823769E8
void Group821DFFF0_82376B98(DrawContext* context, const RenderGraphInstance* graph, uint32_t index); // 0x82376B98
void Group821DFFF0_82BC42A0(uint32_t* indices, const uint32_t* weights, float* values, int32_t count,
                            int32_t total);                                      // 0x82BC42A0
void Group821DFFF0_82BC41A8(const uint32_t* weights, uint32_t* indices, float* values, int32_t total); // 0x82BC41A8
void Set32_0(DrawSettings* settings, uint32_t value);                            // 0x82B6DBF0
void Set32_4(DrawSettings* settings, int32_t value);                             // 0x82B6DC18
void Group821DFFF0_82BC6B88(DrawSettings* settings, uint32_t pass);              // 0x82BC6B88
void Group821DFFF0_82BC6C08(DrawSettings* settings);                             // 0x82BC6C08
void Group821DFFF0_82BC6C98(const DrawSettings* settings, const ModelAsset_10_54* graph, D3DDevice* device); // 0x82BC6C98
