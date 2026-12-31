#pragma once

#include "core/asset_id.h"
#include "game/worlds.h"

struct TextureAsset;

// The texture animation event 0x31 shows at a node (vtable 0x82113D78), 0x70 bytes on the Xbox: a camera-facing
// quad that fades out over 0.3 seconds. A world object of bucket 15.
class NodeTextureEffect final : public LinkedWorldObject
{
public:
    NodeTextureEffect(GameWorld* world, const AssetId* texture, const Vec4& position); // inlined in 0x822623A8
    ~NodeTextureEffect() override; // 0x82314B08, the deleting form of 0x82314B60
    int32_t Update(float frameTime, int32_t index) override;               // 0x82314BB8
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82314C10
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82314D40

    TextureAsset* nodeTexture; // 0x50, handed back to the world's objectHolder with it
    float duration;            // 0x54, how long it lasts
    float timeLeft;            // 0x58, the time left
    float slotTimeLeft[2];     // 0x5C, per viewport slot: timeLeft as Update last saw it
};
