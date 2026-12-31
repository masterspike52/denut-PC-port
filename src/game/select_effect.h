#pragma once

#include <cstdint>

#include "assets/d3d_texture.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/entity.h"
#include "game/world_effects.h"
#include "game/worlds.h"

struct ModelInstanceAttachment;
struct VehicleBlock;
struct TextureAsset;

constexpr int32_t kSelectModels = 256;
constexpr int32_t kSelectVehicleModels = 128;
constexpr int32_t kSelectGroups = 10;

// A block the effect outlines, one of outlinedBlocks's; 20 bytes on the Xbox.
struct OutlinedBlock
{
    VehicleBlock* block; // 0x00
    uint32_t colour;     // 0x04, its outline's colour, 0xRRGGBBAA; blocks of one colour are drawn together
    float scales[2];     // 0x08, per viewport: its scale
    int32_t flashes;     // 0x10, set, its colour's outline flashes white
};

// A body the effect outlines: an entity's movingParts entry, or an entity with a body and a bone of its own.
struct OutlinedBody
{
    MovingPart* bodyEntry; // 0x00
    Vec4 boxMin;           // 0x10, the body's box, set by QueryWorld
    Vec4 boxMax;           // 0x20
    Entity* entity;        // 0x30, read while bodyEntry is null
    void* body;            // 0x34, its body
    int32_t bone;          // 0x38, the bone, -1 for none
};

// The outline around what's selected, and the see-through copy of a vehicle where it would go (vtable 0x820017F8).
// A world object of bucket 25, 124160 bytes on the Xbox; its owner says each step what it's drawn on.
class SelectEffect final : public LinkedWorldObject
{
public:
    explicit SelectEffect(GameWorld* world); // 0x8249BC38
    ~SelectEffect() override;                // 0x8249BF50, the deleting form of 0x8249BEF8
    int32_t Update(float frameTime, int32_t index) override;               // 0x82270CE0
    void PrepareDraw(const RenderFrameMessage* message, int32_t slot) override; // 0x8249C028
    void BeginDraw(const RenderFrameMessage*) override {}
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x8249C680
    void QueryWorld() override;                                                // 0x82272888
    void HandleMessage(void* message) override;                                   // 0x8249E1E0

    // What Update hands its viewport slot's drawing, 0xF180 bytes on the Xbox.
    struct Values
    {
        ModelDrawEntry models[kSelectModels];             // 0x0000, the models outlined
        ModelDrawEntry shownModels[kSelectVehicleModels]; // 0x6000, shownVehicle's models
        ModelDrawEntry secondModels[kSelectModels];       // 0x9000, secondVehicle's models
        int32_t modelCount;                 // 0xF000, how many models holds
        int32_t shownModelCount;            // 0xF004, and shownModels
        int32_t secondModelCount;           // 0xF008, and secondModels
        Vec4 screenFrame[3];                // 0xF010, the frame: its middle, half its width and half its height
        int32_t groupStarts[kSelectGroups]; // 0xF040, each colour's first model
        int32_t groupCounts[kSelectGroups]; // 0xF068, how many it has; 0 ends them
        uint32_t groupColours[kSelectGroups]; // 0xF090, the colour
        int32_t groupFlashes[kSelectGroups]; // 0xF0B8, set, it flashes white
        uint8_t outlinesBlocks;              // 0xF0E0, the effect's
        Vec4 outlineColour;                  // 0xF0F0, the outline's colour without groups
        float cyclePosition;                 // 0xF100, the effect's
        uint8_t hasOutline;                  // 0xF104, set while there is something to outline
        int32_t viewport;                    // 0xF108, the effect's outlineViewport
        float radialAngle;                   // 0xF10C, the effect's
        Vec4 middle;                         // 0xF110, the middle of what's outlined
        Vec4 shownMiddle;                    // 0xF120, shownVehicle's middle
        float radius;                        // 0xF130, the radius of what's outlined
        float shownRadius;                   // 0xF134, shownVehicle's radius
        Vec4 shownPosition;                  // 0xF140, the effect's
        Vec4 shownRotation;                  // 0xF150, the effect's
        int32_t shownFits;                   // 0xF160, the effect's
        float worldTime;                     // 0xF164, the world's time
        int32_t cameraUnderWater[2];         // 0xF168, per viewport: set while its camera is under water
        uint8_t drawsInColour;                     // 0xF170, the effect's
    };

    // What it's drawn on, each cleared by a step; the first one set wins, in Update's order.
    Matrix44 bodyTransform;   // 0x50, modelBody's transform
    Vec4 bodyBoxMin;          // 0x90, and its box
    Vec4 bodyBoxMax;          // 0xA0
    ModelInstance* bodyModel; // 0xB0, a model at a body of its own
    void* modelBody;          // 0xB4, that body
    OutlinedBody outlinedBody; // 0xC0
    InlineArray outlinedBlocks; // 0x100, blocks, as OutlinedBlock
    uint8_t outlinesBlocks;     // 0x114, set to outline outlinedBlocks's
    Entity* outlinedEntity;     // 0x118
    Entity* outlinedVehicle;    // 0x11C, a vehicle
    Entity* secondVehicle;      // 0x120, a second vehicle, outlined together with the rest
    int32_t unk124;             // 0x124, -1 after a step
    const ModelInstanceAttachment* outlinedAttachment; // 0x12C
    uint8_t drawsInColour;                  // 0x130, clear, the models are drawn in the modes with flag 1
    uint8_t* outlineMemory;          // 0x134, the physical memory outlineTexture and blocksOutlineTexture share
    D3DTexture outlineTexture;       // 0x138, the outline at 352x352
    D3DTexture blocksOutlineTexture; // 0x16C, and at 512x512, for outlinedBlocks's
    D3DTexture* silhouetteTexture;   // 0x1A0, the silhouette, 512x512 on the Xbox, here larger with the picture
    D3DTexture* blocksSilhouetteTexture; // outlinedBlocks's, still 512x512; the Xbox uses silhouetteTexture for both
    D3DVertexBuffer* boneBuffers[2]; // 0x1A4, per viewport slot, for models drawn through one bone
    uint32_t boneBufferSize;   // 0x1B0, their size
    void* radialTexture;       // 0x1B4, "selectradial"
    float radialAngle;         // 0x1B8, how far that has turned
    void* perturbationTexture; // 0x1BC, "fxFogWaterPerturbationTexture"
    int32_t outlineViewport;   // 0x1C0, the viewport it's drawn in
    float cyclePosition;       // 0x1C4, 0 to 1 over and over
    uint8_t isFinished;        // 0x1C8, set to have it end
    Entity* shownVehicle;      // 0x1CC, a vehicle to show at shownPosition
    Vec4 shownPosition;        // 0x1D0
    Vec4 shownRotation;        // 0x1E0, turned by this quaternion
    int32_t shownFits;         // 0x1F0, set, it's shown blue, else red
    D3DSurface* shownTarget;   // 0x1F4, the 288x288 target it's drawn into
    D3DSurface* shownDepth;    // 0x1F8, and its depth
    Values slotValues[2]{};    // 0x200, per viewport slot
};

// PrepareDraw for outlinedBlocks's: a silhouette and an outline per colour, combined into blocksSilhouetteTexture
// and blocksOutlineTexture.
void SelectEffect_DrawBlockOutlines(SelectEffect* effect, const RenderFrameMessage* message, int32_t slot); // 0x8249C350
// Makes the silhouette's outline in dest, 512 or 352 square, the latter from four box blurs in the large buffer at the
// offset; with tint it's coloured.
void SelectEffect_MakeOutline(D3DDevice* device, D3DTexture* source, D3DTexture* dest, uint32_t offset, bool big,
                          bool tint, bool narrow, const Vec4& colour); // 0x8249CDA0
// Turns the depth drawn into the source to a silhouette in dest, of the same size; a soft one has smooth edges.
void SelectEffect_MakeSilhouette(D3DDevice* device, D3DTexture* source, D3DTexture* dest, bool isSoft); // 0x8249D3C8
// Adds another silhouette and its outline to the effect's, the blocks' ones when big.
void SelectEffect_AddOutline(SelectEffect* effect, D3DDevice* device, D3DTexture* source, D3DTexture* outline,
                                   bool big, const Vec4& colour); // 0x8249D658
// Draws shownVehicle's models tinted into a texture, then that over the frame.
void SelectEffect_DrawShownVehicle(SelectEffect* effect, const RenderFrameMessage* message, int32_t slot,
                              D3DTexture* depth); // 0x8249DA30
void SelectEffect_DrawQuad(D3DDevice* device, const Vec4* frame); // 0x8249DEB8
void SelectEffect_DrawRotatedUVQuad(const SelectEffect* effect, D3DDevice* device, int32_t slot,
                                     const Vec4* frame);     // 0x8249E008
void SelectEffect_DrawFullscreenTriangle(D3DDevice* device); // 0x8249E388
void SelectEffect_BoxBlurPass(D3DDevice* device, uint32_t size, D3DTexture* source, D3DTexture* dest,
                               bool narrow);                      // 0x8249E440
// The middle and radius around the body's box and each entity that's given.
void SelectEffect_GetCombinedSphere(Vec4* middle, float* radius, const Entity* entity, const OutlinedBody* body,
                              const Entity* entity2, const Entity* entity3); // 0x8249E570
// Grows the sphere around the entity's when there's one already, else sets it to that.
void SelectEffect_AddEntityToSphere(Vec4* middle, float* radius, const Entity* entity, bool grow); // 0x8249E670
// Four vertices of a position, a texcoord and the place on screen.
void SelectEffect_FillWaterVertices(float* vertices, const DrawContext* context, const Vec4* frame); // 0x8249E890
void SelectEffect_DrawWaterOutlineQuad(const DrawContext* context, const Vec4* frame, float angle);     // 0x8249EB68
void SelectEffect_GetBlocksSphere(const InlineArray* blocks, Vec4* middle, float* radius);         // 0x824A07C0
// Fills the entry from the body's model; false when it has none or its entity isn't in a world.
bool SelectEffect_FillBodyEntry(ModelDrawEntry* entry, const OutlinedBody* body); // 0x824A0BE8
// Empties the blocks into the entries colour by colour and returns how many there are.
int32_t SelectEffect_GatherBlockModels(ModelDrawEntry* entries, InlineArray* blocks, int32_t* starts,
                                          int32_t* counts, uint32_t* colours, int32_t* flags,
                                          int32_t viewport); // 0x824A0CE8
