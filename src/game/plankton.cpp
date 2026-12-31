#include "game/plankton.h"

#include <cstring>

#include "core/vector_constants.h"
#include "game/camera.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/named_assets.h"
#include "game/worlds.h"

// 0x8232D1F0
Plankton::Plankton(EffectManager* manager) : EffectSystem(manager)
{
    constexpr float kNoDuration = -1.0f; // flt_820FF2E8
    const float time = manager->world->clock.time;
    EffectSpawnBlock block;
    std::memset(&block, 0, sizeof(block));
    block.marker = kEffectSpawnMarker;
    block.placedAxis = Vec4{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    block.placementFlags[0] = 1;
    AssetId first;
    AssetId second;
    NamedAssets_Find("fxPlankton1Effect", &first);
    NamedAssets_Find("fxPlankton2Effect", &second);
    for (int viewport = 0; viewport < 2; ++viewport)
    {
        firstEffects[viewport] = Effect_Spawn(manager, &first, &block, true, 0, nullptr, time, kNoDuration, nullptr, nullptr);
        secondEffects[viewport] = Effect_Spawn(manager, &second, &block, true, 0, nullptr, time, kNoDuration, nullptr, nullptr);
    }
}

// 0x8232D360
// 0x8232D308 is its deleting form.
Plankton::~Plankton()
{
    for (int viewport = 0; viewport < 2; ++viewport)
    {
        if (firstEffects[viewport])
        {
            EffectManager_RemoveEffect(manager, firstEffects[viewport]);
            firstEffects[viewport] = nullptr;
        }
        if (secondEffects[viewport])
        {
            EffectManager_RemoveEffect(manager, secondEffects[viewport]);
            secondEffects[viewport] = nullptr;
        }
    }
}

// 0x821CA2F0. Each shown viewport's pair goes to its camera's eye, no higher than 15 under the water there; with no
// water below, or past the shown viewports, they're turned off.
void Plankton::Update(GameWorld* world, float)
{
    constexpr float kDepth = 15.0f;
    uint32_t shown = 0;
    for (const Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++shown;
    }
    for (uint32_t viewport = 0; viewport < 2; ++viewport)
    {
        Effect* const first = firstEffects[viewport];
        Effect* const second = secondEffects[viewport];
        if (viewport >= shown)
        {
            if (first)
                first->isActive = 0;
            if (second)
                second->isActive = 0;
            continue;
        }
        if (!first || !second)
            continue;

        const ViewportView& override = g_viewportViews[viewport];
        const Matrix44& view = override.isActive ? override.view : g_viewMatrix;
        const Vec4* const r = view.r;
        first->placedPosition = Vec4{-(r[0].x * r[3].x + r[0].y * r[3].y + r[0].z * r[3].z),
                            -(r[1].x * r[3].x + r[1].y * r[3].y + r[1].z * r[3].z),
                            -(r[2].x * r[3].x + r[2].y * r[3].y + r[2].z * r[3].z), 0.0f};
        float height = 0.0f;
        if (!world->water || !LevelWater_GetHeight(world->water, &first->placedPosition.x, &height, nullptr, 0))
        {
            first->isActive = 0;
            second->isActive = 0;
            continue;
        }
        height -= kDepth;
        if (height < first->placedPosition.y)
            first->placedPosition.y = height;
        second->placedPosition = first->placedPosition;
        first->isActive = 1;
        second->isActive = 1;
    }
}
