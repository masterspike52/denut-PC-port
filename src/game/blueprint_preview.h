#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/app.h"
#include "game/worlds.h"

class BlueprintPreview; // 0x82124C30
struct ChallengeStartDisplay;
struct IngameLoadVehicleDisplay;
struct D3DDevice;
struct D3DTexture;
struct DrawContext;
struct ModelInstance;
struct ObjCreateParams;
struct Profile;

// A blueprint's vehicle drawn turning on blueprint paper into a dynamic texture; vtable 0x82124C30, 0xC40 bytes.
class BlueprintPreview final : public LinkedWorldObject
{
public:
    // A blueprint id from 1 to 1000 is the player's own slot.
    BlueprintPreview(GameWorld* world, const AssetId* blueprint, Profile* player);
    ~BlueprintPreview() override; // 0x824972C8, the deleting form of 0x82497438
    int32_t vf1(float frameTime, int32_t index) override; // 0x82497570
    void vf3(const RenderFrameMessage*) override {}
    void vf4(const RenderFrameMessage*, int32_t) override {}

    static constexpr int kMaxBlocks = 250;

    // A block of the blueprint, 64 bytes on the Xbox.
    struct Block
    {
        Vec4 cell;             // 0x00, its cell, as floats
        ModelInstance* model;  // 0x10, its model
        float angles[3];       // 0x14, its angles: pitch, yaw and roll
        uint32_t lowCorner;    // 0x20, its cells' packed low corner, moved to its cell
        uint32_t highCorner;   // 0x24, and high one
        uint32_t colour;       // 0x28, its colour, 0xFFFFFFFF for its asset's
        AssetId asset;         // 0x2C, its asset
        uint8_t isHighlighted; // 0x30, set to draw it tinted with colour
    };

    Profile* player;                              // 0x50
    AssetId blueprint;                            // 0x54, the blueprint
    ChallengeStartDisplay* challengeStartDisplay; // 0x58, the display it draws for
    IngameLoadVehicleDisplay* loadVehicleDisplay; // 0x5C, the load-vehicle display it draws for
    void* paperTexture;             // 0x60, "blueprintPaperTexture"
    void* pencilTexture;            // 0x64, "blueprintPencilTexture"
    void* colourMapTexture;         // 0x68, "blueprintColourMapTexture"
    int32_t buildFailed;            // 0x6C, set when the blocks couldn't be built
    int32_t isRetired;              // 0x70, set to retire it
    uint32_t textureSize;           // 0x74, the textures' size
    Block* blocks;                  // 0x78
    int32_t blockCount;             // 0x7C, the blocks
    float upTime;                   // 0x80, the time it's been up; the vehicle turns by it
    void* paramsAssets[kMaxBlocks]; // 0x84, per block while building: its params asset
    void* modelAssets[kMaxBlocks];  // 0x46C, its model asset
    void* cellsAssets[kMaxBlocks];  // 0x854, its cells asset
};

// Builds the blocks from the blueprint; 0 when it has none or can't be loaded.
int32_t UsesStr_blueprintPaperTexture_helper(BlueprintPreview* preview); // 0x824984D0
// The blocks' cell bounds: their centre into centre, and the radius plus 1.5 returned.
float entityMindPlayer_util_82498210(const BlueprintPreview* preview, Vec4* centre); // 0x82498210
void entityMindPlayer_util_82498010(D3DDevice* device, D3DTexture* source, D3DTexture* dest); // 0x82498010
void entityMindPlayer_util_824993A8(BlueprintPreview* preview, int32_t mode, const Vec4* centre,
                                   DrawContext* context); // 0x824993A8, draws the blocks
void entityMindPlayer_callback_helper(BlueprintPreview* preview); // 0x82497588
void entityMindPlayer_callback(void* texture, void* data); // 0x82499940, the dynamic texture's; data is the preview
void vehicleBlock_util_82367448(int32_t face, Vec4* out); // 0x82367448, the face's direction
int32_t UsesStr_blueprintPaperTexture_helper_82367510(int32_t face); // 0x82367510, the opposite face
// The block's model, with the blocks asset's flagged parts shown; its bounds' centre and radius go to the outputs.
ModelInstance* ComponentSelection_util(const ObjCreateParams* params, int32_t unk, Vec4* centre, float* radius,
                                       uint8_t freeWhenUnused); // 0x8254FBA0
