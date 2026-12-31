#include "game/hud_indicators.h"

#include <cmath>
#include <iterator>

#include "core/array.h"
#include "core/io/file_requests.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/challenges.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/mp_prompts.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/world_clock.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"

void* g_statusDialBaseClass; // 0x82E0BC58
void* g_statusDialClass;     // 0x82E0BC5C

namespace
{
constexpr int32_t kObjMsgObjectGetIndicatorOverrideData = 157;
constexpr int32_t kLocalPlayerSlots = 2;
constexpr int32_t kWideHologramType = 51;

// objMsgId_Object_GetIndicatorOverrideData, 20 bytes on the Xbox.
struct IndicatorOverrideMessage : WorldMessage
{
    int32_t allowsHologram; // 0x04, whether the type's hologram may show
    Object* hologramObject; // 0x08, the object the hologram shows
    AssetId hologramModel;  // 0x0C, the model the hologram shows
    float arrowRange;       // 0x10, replaces the type's when not negative
};

void Send(Object* object, void* message)
{
    reinterpret_cast<WorldEntityObject*>(object)->HandleMessage(message);
}

MapIcon* CreateIcon(Profile* player, HudIndicatorEntry* entry)
{
    Object* const object = entry->object;
    const int32_t type = entry->type;
    MapScene* const scene = IngameView_GetMapScene(g_app->layoutStack, player);
    if (!scene)
        return nullptr;
    return object ? HudIndicator_CreateImage(scene, object, nullptr, type)
                  : HudIndicator_CreateImage(scene, nullptr, &entry->position, type);
}

bool SameXYZ(const Vec4& a, const Vec4& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

void DestroyIcon(MapIcon* icon)
{
    XuiDestroyObject(icon->image);
    XuiDestroyObject(icon->arrowImage);
    icon->isUsed = 0;
    icon->object = nullptr;
}

// The head of the "scene_indicators" asset; its HudIndicatorDef list starts at 0x38.
struct IndicatorsAsset
{
    AssetId arrowShader; // 0x00, the arrows' vertex shader
    uint8_t unk04[8];
    AssetId defaultArrowTexture; // 0x0C, goes to HudIndicators::defaultArrowTexture
    uint8_t unk10[4];
    float sizesAndRanges[9]; // 0x14, go to HudIndicators::unk1938 to hologramRanges
};

// word_82D8BF5C: a float2 position and a float2 texture coordinate.
constexpr D3DVertexElement kArrowElements[] = {
    {0, 0, 0x2C23A5, 0, 0, 0, 0},
    {0, 8, 0x2C23A5, 0, 5, 0, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}, // D3DDECL_END
};
} // namespace

// 0x825122A8. Loads the asset's arrow shader, texture and sizes, then makes the list of sets and the level elements'
// set.
void HudIndicators_Init(HudIndicators* indicators, const AssetId* id, GameWorld* world)
{
    indicators->world = world;
    indicators->asset = static_cast<const uint8_t*>(Asset_Get(id, 0));
    if (indicators->asset)
    {
        const auto* const asset = reinterpret_cast<const IndicatorsAsset*>(indicators->asset);
        indicators->defaultArrowTexture = Asset_Get(&asset->defaultArrowTexture, 0);
        indicators->unk1938 = asset->sizesAndRanges[0];
        indicators->ownArrowSize = asset->sizesAndRanges[1];
        indicators->offScreenArrowSize = asset->sizesAndRanges[2];
        indicators->onScreenArrowSize = asset->sizesAndRanges[3];
        indicators->iconSize = asset->sizesAndRanges[4];
        indicators->iconOffset = asset->sizesAndRanges[5];
        for (int32_t i = 0; i < 3; ++i)
            indicators->hologramRanges[i] = asset->sizesAndRanges[6 + i];

        void* const shader = Asset_Get(&asset->arrowShader, 0);
        indicators->arrowShader = D3DDevice_CreateVertexShader(shader);
        Asset_Release(shader);
        const uint32_t strides[1] = {16};
        D3DVertexDeclaration* declaration = D3DDevice_CreateVertexDeclaration(kArrowElements);
        D3DVertexShader_Bind(indicators->arrowShader, declaration, strides);
        Resource_UnbindVertexDeclAndRelease(&declaration);
    }
    for (HudIndicatorType& type : indicators->types)
        type.isLoaded = 0;
    indicators->sets = Array_Create(sizeof(HudIndicatorSet*), 4);
    indicators->levelSet = HudIndicators_CreateSet(indicators, 0);
    indicators->isShown = 1;
}

// 0x825136D8. Fills the type's settings from the first list entry whose name is the type.
void HudIndicators_LoadType(HudIndicators* indicators, int32_t type)
{
    HudIndicatorType& settings = indicators->types[type];
    if (settings.isLoaded)
        return;
    WorldLevel* const level = indicators->world->level;
    if (!indicators->asset)
        return;

    const auto* def = reinterpret_cast<const HudIndicatorDef*>(indicators->asset + 0x38);
    while (def->typeName[0] && HudIndicators_FindTypeByName(def->typeName) != type)
        ++def;
    if (!def->typeName[0])
        return;

    settings.isLoaded = 1;
    settings.iconTexture = Asset_Get(&def->iconTexture, 0);
    settings.arrowTexture = Asset_Get(&def->arrowTexture, 0);
    settings.unk0C = def->unk4C;
    settings.arrowRange = def->arrowRange;
    settings.iconRange = def->iconRange;
    settings.hasHologram = def->hasHologram != 0;
    settings.hologramRangeIndex = def->hologramRangeIndex;
    settings.showsHealth = def->showsHealth != 0;
    level->indicators.mapIconTextures[type] = def->mapIconTexture;
    level->indicators.typeNeedsSpecOSpy[type] = def->needsSpecOSpy;
}

// 0x82512550. Adds an indicator of the type to the player's array, with a hologram when the object or the model
// asks for one, and an icon when shown.
void HudIndicators_Add(GameWorld* world, HudIndicatorSet* set, Profile* player, Object* object,
                       const Vec4* position, int32_t type, int32_t shown, uint32_t groups, const AssetId* model,
                       bool atFront)
{
    const uint32_t slot = Player_SlotFromController(player);
    HudIndicators* const indicators = &world->level->indicators;
    HudIndicators_LoadType(indicators, type);
    auto* const entry = static_cast<HudIndicatorEntry*>(atFront ? Array_InsertAt(&set->entries[slot], 0)
                                                                 : Array_Push(&set->entries[slot]));
    entry->object = object;
    entry->groups = groups;
    entry->showsIcon = shown;
    entry->isHidden = 0;
    entry->type = type;
    const HudIndicatorType& settings = indicators->types[type];
    entry->arrowRange = settings.arrowRange;
    entry->hologram = nullptr;
    entry->iconRange = settings.iconRange;

    Object* hologramObject = nullptr;
    AssetId hologramModel = 0;
    bool hologram = settings.hasHologram != 0;
    if (entry->object)
    {
        IndicatorOverrideMessage message{};
        WorldMessage_Init(&message, kObjMsgObjectGetIndicatorOverrideData);
        Send(entry->object, &message);
        if (message.arrowRange >= 0.0f)
            entry->arrowRange = message.arrowRange;
        hologramModel = message.hologramModel;
        hologramObject = message.hologramObject;
        hologram = hologram && message.allowsHologram;
    }
    if (model)
        hologramModel = *model;

    if ((hologram && hologramObject) || hologramModel)
    {
        float range = 0.0f;
        if (Level_IsShowdownTown(&world->assetId))
            range = 250.0f;
        else if (settings.hologramRangeIndex >= 1 && settings.hologramRangeIndex <= 3)
            range = indicators->hologramRanges[settings.hologramRangeIndex - 1];

        // The Xbox hands over an uninitialised vector unless both a model and a position are given.
        Vec4 at{0.0f, 0.0f, 0.0f, 0.0f};
        if (model && position)
            at = *position;
        float size = 17.0f;
        if (range > 0.0f)
        {
            const float scaled = range * 0.3f;
            size = 17.0f - scaled >= 0.0f ? scaled : 17.0f;
        }
        const bool wide = type == kWideHologramType;
        entry->hologram = new HologramEffect(world, reinterpret_cast<Entity*>(hologramObject),
                                         hologramModel ? &hologramModel : nullptr, nullptr, nullptr, nullptr, range,
                                         size, 500.0f, wide ? 7.0f : 3.0f, wide ? 60.0f : 30.0f, at, 1, 0, 0);
    }

    entry->position = position ? *position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    entry->icon = shown ? CreateIcon(player, entry) : nullptr;
}

// 0x8253CEA8
int32_t HudIndicators_AddForLocalPlayers(Entity* entity, HudIndicatorSet* set, int32_t type, const Vec4* position)
{
    GameWorld* const world = entity->world;
    Object* const object = position ? nullptr : reinterpret_cast<Object*>(entity);
    for (int32_t slot = 0; slot < kLocalPlayerSlots; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        if (set)
            HudIndicators_Add(world, set, player, object, position, type, 1, 0, nullptr, false);
        else
            HudIndicators_Add(world, world->level->indicators.levelSet, player, object, position, type, 1,
                              static_cast<uint32_t>(world->level->gameRef), nullptr, false);
    }
    return 1;
}

// 0x82512A38. Gives each local player's shown indicators their missing icons and reads the health of the types that
// keep it; a slot without a player loses its indicators.
void HudIndicators_UpdateSet(HudIndicators* indicators, HudIndicatorSet* set)
{
    for (int32_t slot = 0; slot < kLocalPlayerSlots; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
        {
            HudIndicators_ClearPlayer(set, slot);
            continue;
        }
        Array* const entries = set->entries[slot];
        auto* const end = reinterpret_cast<HudIndicatorEntry*>(entries->end);
        for (auto* entry = reinterpret_cast<HudIndicatorEntry*>(entries->begin); entry < end; ++entry)
        {
            if (entry->showsIcon && !entry->icon)
                entry->icon = CreateIcon(player, entry);
            if (!indicators->types[entry->type].showsHealth)
                continue;
            if (entry->object)
            {
                WorldMessageHealth message{};
                WorldMessage_Init(&message, kObjMsgObjectGetHealth);
                Send(entry->object, &message);
                entry->health = message.health;
            }
            else
            {
                entry->health = 1.0f;
            }
        }
    }
}

// 0x825123E0. A new set with an empty array per player slot, kept on the level's list.
HudIndicatorSet* HudIndicators_CreateSet(HudIndicators* indicators, int32_t mode)
{
    auto* const set = static_cast<HudIndicatorSet*>(Mem_AllocZeroed(sizeof(HudIndicatorSet)));
    set->mode = mode;
    for (Array*& entries : set->entries)
        entries = Array_Create(sizeof(HudIndicatorEntry), 16);
    *static_cast<HudIndicatorSet**>(Array_Push(&indicators->sets)) = set;
    return set;
}

// 0x82512440. Lets the set's holograms go, clears both slots, frees its arrays and takes it off the list.
void HudIndicators_DestroySet(HudIndicators* indicators, HudIndicatorSet* set)
{
    for (Array* entries : set->entries)
    {
        if (!entries)
            continue;
        auto* const end = reinterpret_cast<HudIndicatorEntry*>(entries->end);
        for (auto* entry = reinterpret_cast<HudIndicatorEntry*>(entries->begin); entry < end; ++entry)
        {
            if (entry->hologram)
            {
                entry->hologram->isStopped = 1;
                entry->hologram = nullptr;
            }
        }
    }
    for (int32_t slot = 0; slot < kLocalPlayerSlots; ++slot)
        HudIndicators_ClearPlayer(set, slot);
    for (Array*& entries : set->entries)
    {
        if (entries)
        {
            Mem_Free(entries);
            entries = nullptr;
        }
    }
    Array* const sets = indicators->sets;
    for (size_t i = 0; i < Array_Count(sets);)
    {
        auto* const it = reinterpret_cast<HudIndicatorSet**>(sets->begin) + i;
        if (*it == set)
        {
            Mem_Free(*it);
            Array_RemoveElement(sets, it);
            continue;
        }
        ++i;
    }
}

// 0x82512898. Removes the player's indicators of the object, or without one those at the position, with their icons
// and holograms.
void HudIndicators_Remove(HudIndicatorSet* set, Profile* player, Object* object, const Vec4* position)
{
    const uint32_t slot = Player_SlotFromController(player);
    Array* const entries = set->entries[slot];
    if (!entries)
        return;
    for (size_t i = 0; i < Array_Count(entries);)
    {
        auto* const entry = reinterpret_cast<HudIndicatorEntry*>(entries->begin) + i;
        if (object ? entry->object != object : !SameXYZ(entry->position, *position))
        {
            ++i;
            continue;
        }
        if (entry->showsIcon && entry->icon)
        {
            if (Object* const marked = entry->object)
            {
                if (MapScene* const scene = IngameView_GetMapScene(g_app->layoutStack, player))
                    HudIndicators_DestroyMatching(scene, marked, nullptr);
            }
            else
            {
                HudIndicators_DestroyIconAt(player, &entry->position);
            }
            entry->icon = nullptr;
        }
        if (entry->hologram)
        {
            entry->hologram->isStopped = 1;
            entry->hologram = nullptr;
        }
        Array_RemoveElement(entries, entry);
    }
}

// 0x821DB010. The player's indicator of the object, or without one the first at the position.
HudIndicatorEntry* HudIndicators_FindEntry(HudIndicatorSet* set, Profile* player, Object* object, const Vec4* position)
{
    Array* const entries = set->entries[Player_SlotFromController(player)];
    if (!entries)
        return nullptr;
    auto* const begin = reinterpret_cast<HudIndicatorEntry*>(entries->begin);
    auto* const end = reinterpret_cast<HudIndicatorEntry*>(entries->end);
    for (HudIndicatorEntry* entry = begin; entry < end; ++entry)
    {
        if (object ? entry->object == object : SameXYZ(entry->position, *position))
            return entry;
    }
    return nullptr;
}

// 0x821DB0D8
void HudIndicators_SetIconState(Profile* player, MapIcon* icon, int32_t state)
{
    if (MapScene* const scene = IngameView_GetMapScene(g_app->layoutStack, player))
        MapScene_SetIconState(scene, icon, state);
}

// 0x825C8A20. Clear while needsSpecOSpy is set and the scene's specOSpyActive isn't, else opacity in state 1 and a
// quarter of it in 2.
void MapScene_UpdateIconOpacity(MapScene* scene, MapIcon* icon)
{
    if (icon->needsSpecOSpy && !scene->specOSpyActive)
        XuiElementSetOpacity(icon->image, 0.0f);
    else if (icon->state == 1)
        XuiElementSetOpacity(icon->image, icon->opacity);
    else if (icon->state == 2)
        XuiElementSetOpacity(icon->image, icon->opacity * 0.25f);
}

// 0x825C8920. Hides both of the icon's images for state 0 and shows them leaving it, then sets its opacity.
void MapScene_SetIconState(MapScene* scene, MapIcon* icon, int32_t state)
{
    if (icon->state == state)
        return;
    void* first = nullptr;
    void* second = nullptr;
    if (XuiCpp_InstanceFromHandle(icon->image, &first) < 0 || XuiCpp_InstanceFromHandle(icon->arrowImage, &second) < 0)
        return;
    if (!state || !icon->state)
    {
        const int32_t show = state ? 1 : 0;
        XuiElementSetShow(*static_cast<void**>(first), show);
        XuiElementSetShow(*static_cast<void**>(second), show);
    }
    icon->state = state;
    MapScene_UpdateIconOpacity(scene, icon);
}

namespace
{
// Turns the player's indicator for the object or position on or off: its hologram's wantsShown and its icon.
void SetEntryActive(HudIndicatorSet* set, Profile* player, Object* object, const Vec4* position, int32_t active)
{
    HudIndicatorEntry* const entry = HudIndicators_FindEntry(set, player, object, position);
    if (!entry)
        return;
    HologramEffect* const hologram = entry->hologram;
    entry->isHidden = active == 0;
    if (hologram && hologram->wantsShown != active)
    {
        hologram->wantsShown = active;
        LevelScript_RecordHologramShown(hologram);
    }
    if (entry->icon)
        HudIndicators_SetIconState(player, entry->icon, active != 0);
}
} // namespace

// 0x825129C0. The level elements' set's indicator.
void HudIndicators_SetLevelIndicatorActive(HudIndicators* indicators, Profile* player, Object* object,
                                        const Vec4* position, int32_t active)
{
    SetEntryActive(indicators->levelSet, player, object, position, active);
}

// 0x8253D040. Each local player's indicator for the entity in the set, or in the level elements' set without one.
void HudIndicators_SetActiveForLocalPlayers(Entity* entity, HudIndicatorSet* set, int32_t active)
{
    auto* const object = reinterpret_cast<Object*>(entity);
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        if (set)
        {
            SetEntryActive(set, player, object, nullptr, active);
        }
        else
        {
            auto* const world = reinterpret_cast<GameWorld*>(entity->world);
            HudIndicators_SetLevelIndicatorActive(&world->level->indicators, player, object, nullptr, active);
        }
    }
}

// 0x821ED900. Removes each local slot's indicators with the groups, their icons first; holograms are left alone.
void HudIndicators_RemoveGroups(HudIndicatorSet* set, uint32_t groups)
{
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        Array* const entries = set->entries[slot];
        if (!entries)
            continue;
        for (size_t i = 0; i < Array_Count(entries);)
        {
            auto* const entry = reinterpret_cast<HudIndicatorEntry*>(entries->begin) + i;
            if (entry->groups != groups)
            {
                ++i;
                continue;
            }
            if (entry->showsIcon && entry->icon)
            {
                if (Object* const marked = entry->object)
                {
                    if (MapScene* const scene = IngameView_GetMapScene(g_app->layoutStack, player))
                        HudIndicators_DestroyMatching(scene, marked, nullptr);
                }
                else
                {
                    HudIndicators_DestroyIconAt(player, &entry->position);
                }
                entry->icon = nullptr;
            }
            Array_RemoveElement(entries, entry);
        }
    }
}

// 0x825137E8. Removes the slot's icons, lets its holograms go and empties its array.
void HudIndicators_ClearPlayer(HudIndicatorSet* set, uint32_t slot)
{
    Array* const entries = set->entries[slot];
    if (!entries)
        return;
    Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
    auto* const end = reinterpret_cast<HudIndicatorEntry*>(entries->end);
    for (auto* entry = reinterpret_cast<HudIndicatorEntry*>(entries->begin); entry < end; ++entry)
    {
        if (entry->showsIcon)
        {
            if (Object* const object = entry->object)
            {
                if (MapScene* const scene = IngameView_GetMapScene(g_app->layoutStack, player))
                    HudIndicators_DestroyMatching(scene, object, nullptr);
            }
            else
            {
                HudIndicators_DestroyIconAt(player, &entry->position);
            }
        }
        if (entry->hologram)
        {
            entry->hologram->isStopped = 1;
            entry->hologram = nullptr;
        }
    }
    set->entries[slot]->end = set->entries[slot]->begin;
}

// 0x825C8880. Removes the first icon in use that marks the object, or without an object that sits at the position.
void HudIndicators_DestroyMatching(MapScene* scene, Object* object, const Vec4* position)
{
    for (MapIcon& icon : scene->icons)
    {
        if (!icon.isUsed)
            continue;
        if (object ? icon.object == object : SameXYZ(icon.position, *position))
        {
            DestroyIcon(&icon);
            return;
        }
    }
}

// 0x8255A548. Removes the player's first icon in use at the position.
void HudIndicators_DestroyIconAt(Profile* player, const Vec4* position)
{
    MapScene* const scene = IngameView_GetMapScene(g_app->layoutStack, player);
    if (!scene)
        return;
    for (MapIcon& icon : scene->icons)
    {
        if (icon.isUsed && SameXYZ(icon.position, *position))
        {
            DestroyIcon(&icon);
            return;
        }
    }
}

// 0x82256190. The band of the dial the value falls in, with how far round the needle points (each band a fifth).
// At or below the first threshold that's band 0 at 0; above the last, the last band at 1.
int32_t StatusDial_ValueToNeedle(const StatusDial* dial, float value, float* fraction)
{
    if (value <= dial->thresholds[0])
    {
        *fraction = 0.0f;
        return 0;
    }
    const int32_t count = dial->thresholdCount;
    if (value > dial->thresholds[count - 1])
    {
        *fraction = 1.0f;
        return count - 1;
    }
    float low = 0.0f;
    float high = 0.2f;
    for (int32_t i = 0; i < count - 1; ++i)
    {
        if (value > dial->thresholds[i] && value <= dial->thresholds[i + 1])
        {
            *fraction = Math_Remap(value, dial->thresholds[i], dial->thresholds[i + 1], low, high);
            return i;
        }
        low = high;
        high += 0.2f;
    }
    *fraction = 0.0f;
    return -1;
}

// 0x8225F050. Spread, the thresholds go evenly from 0 to the value and the band is the last; else the band is the
// last threshold the value is above, short of the last.
int32_t StatusDial_SetBandForValue(StatusDial* dial, float value, bool spread)
{
    dial->band = -1;
    if (spread)
    {
        const int32_t count = dial->thresholdCount;
        const float step = count ? value / static_cast<float>(count - 1) : 0.0f;
        float threshold = 0.0f;
        for (int32_t i = 0; i < dial->thresholdCount; ++i, threshold += step)
            dial->thresholds[i] = threshold;
        dial->band = dial->thresholdCount - 1;
        return dial->band;
    }
    if (value <= dial->thresholds[0])
        dial->band = 0;
    else
    {
        for (int32_t i = 0; i < dial->thresholdCount - 1 && value > dial->thresholds[i]; ++i)
            dial->band = i;
    }
    if (dial->band == -1)
        dial->band = 0;
    return dial->band;
}

// 0x821CE280
StatusDial* StatusDial_FromHandle(void* object)
{
    if (!g_statusDialClass)
    {
        g_statusDialClass = XuiFindClass(u"XuiClass_StatusDial_c");
        g_statusDialBaseClass = XuiFindClass(u"XuiControl");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<StatusDial*>(instance);
}

// 0x821CC780. Shows the speed objective's needle and swings it round its dial for the speed.
void MapScene_ShowSpeedTarget(MapScene* scene, float speed)
{
    constexpr float kNeedleLength = -15.0f; // flt_82DA32D8
    constexpr float kPi = 3.14159274f;
    XuiElementSetShow(scene->speedTarget, 1);
    scene->targetSpeed = speed;
    scene->targetBlinks = 0;
    scene->targetBlinkTimer = 0.3f;
    float fraction;
    StatusDial_ValueToNeedle(scene->speedo, speed, &fraction);
    const float angle = -((fraction * (2.0f * kPi) - kPi) + kPi);
    const Vec4 tip = Vector3_RotateAboutY(Vec4{kNeedleLength, 0.0f, scene->centreY - 12.5f, 0.0f}, angle);
    const Vec4 position{scene->centreX + tip.x, scene->centreY + tip.z, 0.0f, 0.0f};
    XuiElement_SetPositionFromHandle(scene->speedTarget, &position);
    XuiElement_SetPositionFromHandle(scene->speedTargetAlternate, &position);
    Vec4 rotation;
    Quat_FromPitchYawRoll(&rotation, 0.0f, 0.0f, -angle);
    XuiElement_SetRotationFromHandle(scene->speedTarget, &rotation);
    XuiElement_SetRotationFromHandle(scene->speedTargetAlternate, &rotation);
}

// 0x82233DE8. The Xbox works out the other two angles of the rotation as well and drops them.
float PlayerCamera_GetYaw(const PlayerCamera* body)
{
    const Vec4& q = body->camera.rotation;
    const float x2 = q.x * 2.0f;
    const float y2 = q.y * 2.0f;
    const float sine = q.w * y2 + q.z * 2.0f * q.x;
    const float cosine = 1.0f - (q.y * y2 + q.x * x2);
    const float length = std::sqrt(cosine * cosine + sine * sine);
    if (length <= 0.000001)
        return 0.0f;
    return Math_Atan2(sine, cosine);
}

namespace
{
constexpr float kMapPi = 3.14159274f; // flt_82109804
constexpr int32_t kObjMsgVehicleGetActiveSpecOSpy = 306; // objMsgId_Banjo_Vehicle_GetActiveSpecOSpy
const char16_t kIndicatorTextureName[] = u"tex://indicatortexture%d_%d"; // the type, then the scene's slot

// objMsgId_Banjo_Vehicle_GetActiveSpecOSpy, 8 bytes on the Xbox.
struct SpecOSpyMessage : WorldMessage
{
    Entity* specOSpy; // 0x04, the ride's active Spec-O-Spy
};

// Shows the icon's arrow with the image, left of the icon's corner and the drop above it.
void PlaceArrow(MapScene* scene, MapIcon* icon, const char16_t* image, float x, float y,
                float drop)
{
    XuiImageElement_SetImagePath(icon->arrowImage, image);
    const Vec4 at{icon->halfWidth + x - scene->arrowOffset, icon->halfHeight + y - drop, 0.0f, 0.0f};
    XuiElement_SetPositionFromHandle(icon->arrowImage, &at);
}
} // namespace

// 0x82233EF8. Round the player the offset is scaled to the map, kept within iconReach and turned with the player's
// view; a Spec-O-Spy the player's ride has active stands in for the player.
void MapScene_PlaceIcon(MapScene* scene, MapIcon* icon)
{
    Vec4 position;
    if (icon->object)
    {
        WorldMessagePosition message;
        WorldMessage_Init(&message, kObjMsgObjectGetPosition);
        Send(icon->object, &message);
        position = message.position;
    }
    else
    {
        position = icon->position;
    }
    Profile* const player = scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
    if (!player || player->isAI)
        return;
    Entity* const avatar =
        static_cast<uint32_t>(player->padIndex) < 4 ? g_uiWorld->players[player->padIndex].entity : nullptr;
    if (!avatar)
        return;

    Vec4 at = avatar->position;
    float yaw = PlayerCamera_GetYaw(avatar->camera);
    Entity* const ride = avatar->ride;
    if (ride && ride->isSpecospyOut)
    {
        SpecOSpyMessage message;
        WorldMessage_Init(&message, kObjMsgVehicleGetActiveSpecOSpy);
        Send(reinterpret_cast<Object*>(ride), &message);
        if (Entity* const spy = message.specOSpy)
        {
            at = spy->position;
            float angles[3];
            Entity_GetWorldAngles(spy, angles);
            yaw = angles[1] - kMapPi;
        }
    }

    float x;
    float y;
    if (icon->onWholeMap)
    {
        x = (position.x / scene->worldWidth + 0.5f) * scene->wholeMapWidth - icon->halfWidth;
        y = (position.z / scene->worldDepth + 0.5f) * scene->wholeMapHeight - icon->halfHeight;
    }
    else
    {
        Vec4 offset{(at.x - position.x) / scene->worldWidth * static_cast<float>(scene->mapTextureWidth), 0.0f,
                    (at.z - position.z) / scene->worldDepth * static_cast<float>(scene->mapTextureHeight), 0.0f};
        const float length = std::sqrt(offset.x * offset.x + offset.z * offset.z);
        if (length > scene->iconReach)
        {
            const float scale = scene->iconReach / length;
            offset.x *= scale;
            offset.z *= scale;
        }
        const Vec4 turned = Vector3_RotateAboutY(offset, -(yaw + kMapPi));
        x = scene->centreX + turned.x - icon->halfWidth;
        y = scene->centreY + turned.z - icon->halfHeight;
    }
    const Vec4 corner{x, y, 0.0f, 0.0f};
    XuiElement_SetPositionFromHandle(icon->image, &corner);

    // The Xbox reads the opacity unset when the getter fails.
    float opacity = 0.0f;
    XuiElementGetOpacity(icon->image, &opacity);
    if (opacity <= 0.0f)
    {
        XuiElementSetOpacity(icon->arrowImage, 0.0f);
        return;
    }
    const float rise = position.y - at.y;
    const float level = icon->isAboveOrBelow ? 8.0f : 10.0f;
    const bool off = rise < -level || rise > level;
    icon->isAboveOrBelow = off;
    if (!off)
    {
        XuiElementSetOpacity(icon->arrowImage, 0.0f);
        XuiElementSetOpacity(icon->arrowImage, opacity);
        PlaceArrow(scene, icon, scene->levelArrowImage, x, y, 21.0f);
    }
    else if (rise > 0.0f)
    {
        XuiElementSetOpacity(icon->arrowImage, opacity);
        PlaceArrow(scene, icon, scene->upArrowImage, x, y, 21.0f);
    }
    else if (rise < 0.0f)
    {
        XuiElementSetOpacity(icon->arrowImage, opacity);
        PlaceArrow(scene, icon, scene->downArrowImage, x, y, 14.25f);
    }
}

// 0x8254B058
int32_t XuiTextureCache_AddTextureRecord(const TextureRecord* texture, const char16_t* name, void** handle, int32_t index)
{
    XuiTextureInfo info{};
    info.width = TextureRecord_GetWidth(texture);
    info.height = TextureRecord_GetHeight(texture);
    info.levelCount = 1;
    info.depth = 24;
    info.resourceType = 3;
    info.usage = 0;
    uint32_t format = 0;
    TextureRecord_GetFormat(texture, &format);
    info.format = format;
    D3DTexture* d3dTexture = nullptr;
    TextureResource_D3DTexture(reinterpret_cast<const TextureAsset*>(texture), &d3dTexture);
    return XuiTextureCache_Add(name, d3dTexture + index, &info, handle);
}

// 0x82244F58. The type's texture is loaded and named for XUI on first use; the icon gets an image of it and an arrow
// image, both sized and placed.
MapIcon* HudIndicator_CreateImage(MapScene* scene, Object* object, const Vec4* position,
                                              int32_t type)
{
    constexpr size_t kNameLength = 2048;
    constexpr uint32_t kSizeMode = 4;
    char16_t name[kNameLength] = {};
    if (!type)
        return nullptr;
    if (!scene->iconTextures[type])
    {
        const HudIndicators* const indicators = &scene->app->activeWorld->level->indicators;
        const AssetId* const texture = &indicators->mapIconTextures[type];
        if (*texture)
        {
            scene->iconTextures[type] = Asset_Get(texture, 0);
            WString_Printf(name, kNameLength, kIndicatorTextureName, type, scene->userIndex);
            XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(scene->iconTextures[type]), name,
                                 &scene->iconTextureHandles[type], 0);
        }
        scene->typeNeedsSpecOSpy[type] = indicators->typeNeedsSpecOSpy[type];
        if (!scene->iconTextures[type])
            return nullptr;
    }

    MapIcon* icon = nullptr;
    for (MapIcon& slot : scene->icons)
    {
        if (!slot.isUsed)
        {
            icon = &slot;
            break;
        }
    }
    if (!icon)
        return nullptr;
    icon->object = object;
    icon->type = type;
    icon->onWholeMap = 0;
    icon->isUsed = 1;
    icon->isAboveOrBelow = 0;
    icon->position = position ? *position : Vec4{0.0f, 0.0f, 0.0f, 0.0f}; // v77
    icon->unk1C = 0;
    XuiCreateObject(u"XuiImage", &icon->image);
    XuiCreateObject(u"XuiImage", &icon->arrowImage);
    XuiElementAddChild(scene->indicatorGroup, icon->arrowImage);
    XuiElementAddChild(scene->indicatorGroup, icon->image);
    WString_Printf(name, kNameLength, kIndicatorTextureName, type, scene->userIndex);
    XuiImageElement_SetImagePath(icon->image, name);
    XuiImageElement_SetImagePath(icon->arrowImage, scene->upArrowImage);

    const auto* const texture = static_cast<const TextureRecord*>(scene->iconTextures[type]);
    const float width = static_cast<float>(TextureRecord_GetWidth(texture));
    const float height = static_cast<float>(TextureRecord_GetHeight(texture));
    icon->halfWidth = width * 0.325f;
    icon->halfHeight = height * 0.325f;
    icon->needsSpecOSpy = scene->typeNeedsSpecOSpy[type];
    XuiElementSetBounds(icon->image, width * 0.65f, height * 0.65f);
    XuiElementSetBounds(icon->arrowImage, scene->arrowWidth * 0.75f, scene->arrowHeight * 0.75f);

    uint32_t id = 0;
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    XuiObjectGetPropertyId(icon->image, u"SizeMode", &id);
    XUIElementPropVal_SetUint(&value, kSizeMode);
    XuiObjectSetProperty(icon->image, id, 0, &value);
    XuiObjectSetProperty(icon->arrowImage, id, 0, &value);
    icon->state = 1;
    icon->opacity = 1.0f;
    MapScene_UpdateIconOpacity(scene, icon);
    MapScene_PlaceIcon(scene, icon);
    XUIElementPropVal_Clear(&value);
    return icon;
}

namespace
{
constexpr float kMetresPerSecondToMph = 2.237f;
constexpr float kSpeedoTop = 300.0f;     // flt_820FF2DC
constexpr float kTargetBlink = 0.3f;     // flt_821003F8
constexpr float kTargetFirstBlink = 0.01f; // flt_821051C0
constexpr int32_t kTargetBlinkCue = 14;
constexpr int kSpeedoInDone = 3;
constexpr int kSpeedoOutDone = 6;

// The table at 0x82D8B0A4: the speedo's named frames, found into MapScene::speedoFrames.
const char16_t* const kSpeedoFrames[kSpeedoFrameCount] = {
    u"DoNothing",
    u"SpeedoDialTransInStart",
    u"SpeedoDialTransInEnd",
    u"SpeedoDialTransInDone",
    u"SpeedoDialTransOutStart",
    u"SpeedoDialTransOutEnd",
    u"SpeedoDialTransOutDone",
};

// A hide reason: while set the scene's hideCount is raised once for it.
void SetHidden(MapScene* scene, int32_t& reason, bool hidden)
{
    if (hidden == (reason != 0))
        return;
    reason = hidden ? 1 : 0;
    scene->hideCount += hidden ? 1 : -1;
}

void* LoadArrow(const char* name, const char16_t* texture, void** handle)
{
    AssetId id{};
    NamedAssets_Find(name, &id);
    void* const asset = Asset_Get(&id, 0);
    XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(asset), texture, handle, 0);
    return asset;
}

void ReleaseAsset(void*& asset)
{
    if (asset)
    {
        Asset_Release(asset);
        asset = nullptr;
    }
}
} // namespace

// 0x825C81A8
int32_t Map_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MapScene();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825C82C8. Lets go of the indicator textures, the map and the three arrows.
MapScene::~MapScene()
{
    for (int type = 1; type < 201; ++type)
    {
        if (iconTextures[type])
        {
            XuiTextureCache_Release(iconTextureHandles[type], 1);
            Asset_Release(iconTextures[type]);
            iconTextures[type] = nullptr;
        }
    }
    XuiTextureCache_Release(mapTextureHandle, 1);
    XuiTextureCache_Release(upArrowHandle, 1);
    XuiTextureCache_Release(downArrowHandle, 1);
    XuiTextureCache_Release(levelArrowHandle, 1);
    ReleaseAsset(mapTexture);
    ReleaseAsset(upArrowTexture);
    ReleaseAsset(downArrowTexture);
    ReleaseAsset(levelArrowTexture);
}

// 0x825C8278 is the deleting form: the dtor, then Mem_Free.

// 0x825C83B0. Loads the level's map and the arrows, each named for XUI by the scene's slot, and sizes the map to
// the world's bounds; the speedo starts out.
int32_t MapScene::OnInit(const void*)
{
    constexpr float kArrowOffset = 0.375f; // flt_820F8380
    constexpr float kIconReach = 0.75f;    // flt_8210045C
    constexpr float kFillOffset = -0.5f;   // flt_82107D4C
    const uint8_t slot = userIndex;
    GameWorld* const world = app->activeWorld;
    const AssetId* const map = &world->level->indicators.mapTexture;
    XuiElementGetChildById(object, u"Map", &mapImage);
    XuiElementGetChildById(object, u"Arrow", &playerArrow);
    XuiElementGetChildById(object, u"NorthMarker", &northMarker);
    XuiElementGetChildById(object, u"SpeedoDial", &speedoDial);
    XuiElementGetChildById(object, u"NoSpeedoFrame", &noSpeedoFrame);
    XuiElementGetChildById(object, u"SpeedTarget", &speedTarget);
    XuiElementGetChildById(object, u"SpeedTarget1", &speedTargetAlternate);
    XuiElementGetChildById(object, u"IndicatorGroup", &indicatorGroup);
    XuiElementGetChildById(object, u"PoliceBribed", &policeBribed);
    XuiElementGetChildById(object, u"PoliceActive", &policeActive);
    if (g_isOnline)
    {
        XuiElementSetShow(policeBribed, 0);
        XuiElementSetShow(policeActive, 0);
    }
    speedo = StatusDial_FromHandle(speedoDial);
    usesSceneStacks = 0;
    WString_Printf(upArrowImage, std::size(upArrowImage), u"tex://mapuparrowtexture_%d", slot);
    WString_Printf(downArrowImage, std::size(downArrowImage), u"tex://mapdownarrowtexture_%d", slot);
    WString_Printf(levelArrowImage, std::size(levelArrowImage), u"tex://mapnoarrowtexture_%d", slot);
    upArrowTexture = LoadArrow("mapup_arrow", upArrowImage, &upArrowHandle);
    downArrowTexture = LoadArrow("mapdown_arrow", downArrowImage, &downArrowHandle);
    levelArrowTexture = LoadArrow("mapno_arrow", levelArrowImage, &levelArrowHandle);
    arrowWidth = static_cast<float>(TextureRecord_GetWidth(static_cast<const TextureRecord*>(downArrowTexture)));
    arrowOffset = arrowWidth * kArrowOffset;
    arrowHeight = static_cast<float>(TextureRecord_GetHeight(static_cast<const TextureRecord*>(downArrowTexture)));

    mapTexture = Asset_Get(map, 0);
    mapTextureWidth = TextureRecord_GetWidth(static_cast<const TextureRecord*>(mapTexture));
    mapTextureHeight = TextureRecord_GetHeight(static_cast<const TextureRecord*>(mapTexture));
    char16_t name[2048] = {};
    WString_Printf(name, std::size(name), u"tex://maptexture%d", slot);
    XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(mapTexture), name, &mapTextureHandle, 0);
    XuiFigure_SetTexture(mapImage, name);

    const Vec4 low = world->lowCorner;
    const Vec4 high = world->highCorner;
    worldMinZ = low.z;
    worldMinX = low.x;
    worldWidth = high.x - low.x;
    worldDepth = high.z - low.z;
    XuiSend_XM_GET_BOUNDS(mapImage, &mapWidth, &mapHeight);
    XuiSend_XM_GET_BOUNDS(speedoDial, &speedoWidth, &speedoHeight);
    Vec4 position;
    XuiElementGetPosition(object, &position);
    centreX = speedoWidth * 0.5f;
    centreY = speedoHeight * 0.5f;
    speedoCentre = Vec4{speedoCentre.x + speedoWidth * 0.5f, 0.0f, speedoCentre.y + speedoHeight * 0.5f, 0.0f};
    mapHalfWidth = mapWidth * 0.5f;
    mapHalfHeight = mapHeight * 0.5f;
    iconReach = mapHalfWidth * kIconReach;
    hiddenByGame = 0;
    hiddenByPartyLink = 0;
    hiddenWithoutAvatar = 0;
    const float across = static_cast<float>(mapTextureWidth) / mapWidth;
    const float down = static_cast<float>(mapTextureHeight) / mapHeight;
    fillScaleX = across / worldWidth;
    fillScaleZ = down / worldDepth;
    fillOffsetX = (across - 1.0f) * kFillOffset - 0.5f;
    fillOffsetY = (down - 1.0f) * kFillOffset - 0.5f;
    for (MapIcon& icon : icons)
    {
        icon.isUsed = 0;
        icon.object = nullptr;
    }
    isRiding = 0;
    speedoState = 0;
    speedoFramesFound = 0;
    usesHideReasons = 1;
    specOSpyActive = 0;
    return 1;
}

// 0x821E05B8. Hides the scene for each reason that holds, turns the map and its arrows with the player or the
// Spec-O-Spy their ride has active, places the icons and, on a ride, swings the speedo.
void MapScene::Update(float)
{
    GameWorld* const world = app->activeWorld;
    if (usesHideReasons)
    {
        if (g_isOnline && UIManager_Get()->isInLobby)
            SetHidden(this, hiddenByPartyLink, !MultiplayerPrompts_IsTopMenuHidden());
        const bool shown = !world->holds.holdCounts[1] && world->holds.releaseTimers[1] <= 0.0f && Transitions_IsIdle();
        SetHidden(this, hiddenByGame, !shown);
    }
    Profile* const player = userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(userIndex);
    Entity* const avatar = player && !player->isAI && static_cast<uint32_t>(player->padIndex) < 4
                               ? g_uiWorld->players[player->padIndex].entity
                               : nullptr;
    if (!avatar)
    {
        SetHidden(this, hiddenWithoutAvatar, true);
        return;
    }
    SetHidden(this, hiddenWithoutAvatar, false);

    Vec4 at = avatar->position;
    float angles[3];
    Entity_GetWorldAngles(avatar, angles);
    float heading = angles[1];
    float yaw = PlayerCamera_GetYaw(avatar->camera);
    Entity* const ride = avatar->ride;
    if (ride && ride->isSpecospyOut)
    {
        SpecOSpyMessage message;
        WorldMessage_Init(&message, kObjMsgVehicleGetActiveSpecOSpy);
        Send(reinterpret_cast<Object*>(ride), &message);
        if (Entity* const spy = message.specOSpy)
        {
            at = spy->position;
            Entity_GetWorldAngles(spy, angles);
            heading = angles[1];
            yaw = angles[1] - kMapPi;
        }
    }
    const float centre[3] = {(at.x - worldMinX) * fillScaleX + fillOffsetX, (at.z - worldMinZ) * fillScaleZ + fillOffsetY, 0.0f};
    Vec4 rotation;
    Quat_FromPitchYawRoll(&rotation, 0.0f, 0.0f, yaw);
    XuiElement_SetRotationFromHandle(northMarker, &rotation);
    Quat_FromPitchYawRoll(&rotation, 0.0f, 0.0f, yaw - heading + kMapPi);
    XuiElement_SetRotationFromHandle(playerArrow, &rotation);
    Map_c_UpdateFillTransform(this, centre, yaw);
    for (MapIcon& icon : icons)
    {
        if (icon.isUsed)
            MapScene_PlaceIcon(this, &icon);
    }

    if (ride)
    {
        isRiding = 1;
        const Vec4& velocity = ride->velocity;
        float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z) *
                      kMetresPerSecondToMph;
        if (targetSpeed != 0.0f && (XuiElementIsShown(speedTarget) || XuiElementIsShown(speedTargetAlternate)))
        {
            if (speed < targetSpeed)
            {
                targetBlinks = 0;
                XuiElementSetShow(speedTarget, 1);
                XuiElementSetShow(speedTargetAlternate, 0);
            }
            else if (!targetBlinks)
            {
                targetBlinks = 1;
                targetBlinkTimer = kTargetFirstBlink;
            }
            else if (WorldClock_CountDown(&g_uiWorld->clock, &targetBlinkTimer))
            {
                const bool first = XuiElementIsShown(speedTarget);
                XuiElementSetShow(speedTarget, !first);
                XuiElementSetShow(speedTargetAlternate, first);
                targetBlinkTimer = kTargetBlink;
                Audio_PlayCueFromTable(g_frontendSounds, kTargetBlinkCue);
            }
            speed = speed - targetSpeed >= 0.0f ? targetSpeed : speed;
        }
        StatusDial_ValueToNeedle(speedo, speed, &speedo->targetNeedle);
        StatusDial_SetBandForValue(speedo, kSpeedoTop, false);
    }
    else
    {
        isRiding = 0;
    }

    if (!speedoFramesFound)
    {
        speedoFramesFound = 1;
        for (int i = 0; i < kSpeedoFrameCount; ++i)
        {
            if (XuiElementFindNamedFrame(object, kSpeedoFrames[i], &speedoFrames[i]) < 0)
            {
                speedoFramesFound = 0;
                break;
            }
        }
    }
    if (speedoFramesFound)
    {
        XuiTimeline* timeline = nullptr;
        if (XuiElementGetTimeline(object, &timeline) >= 0 && timeline->reachedFrame >= 0)
            SpeedoDial_PlayTransition(this, timeline->namedFrames[timeline->reachedFrame].name);
    }
    if (!hideCount)
        g_uiWorld->isMapShown = 1;
}

// 0x825C89E0
void* MapScene::SaveState()
{
    auto* const state = static_cast<MapState*>(Mem_Alloc(sizeof(MapState)));
    state->sceneIndex = sceneIndex;
    return state;
}

// 0x8225B4E0
void Map_c_UpdateFillTransform(MapScene* scene, const float* position, float angle)
{
    constexpr float kRadiansToDegrees = 57.29578f; // flt_82109C9C
    XUIElementPropVal fill;
    XUIElementPropVal translation;
    XUIElementPropVal rotation;
    XUIElementPropVal_Init(&fill);
    XUIElementPropVal_Init(&translation);
    XUIElementPropVal_Init(&rotation);
    const Vec4 turned = Vector3_RotateAboutY(Vec4{-position[0], -position[2], -position[1], 0.0f}, -angle);
    const float offset[3] = {-turned.x, -turned.z, -turned.y};
    uint32_t id = 0;
    XuiObjectGetPropertyId(scene->mapImage, u"Fill", &id);
    XuiObjectGetProperty(scene->mapImage, id, 0, &fill);
    XuiPropObject_GetPropertyId(fill.pointer, u"Translation", &id);
    XUIElementPropVal_SetVector(&translation, offset);
    XuiPropObject_SetProperty(fill.pointer, id, 0, &translation);
    XuiPropObject_GetPropertyId(fill.pointer, u"Rotation", &id);
    XUIElementPropVal_SetFloat(&rotation, -angle * kRadiansToDegrees);
    XuiPropObject_SetProperty(fill.pointer, id, 0, &rotation);
    XUIElementPropVal_Clear(&rotation);
    XUIElementPropVal_Clear(&translation);
    XUIElementPropVal_Clear(&fill);
}

// 0x821B3DA8
void SpeedoDial_PlayTransition(MapScene* scene, const char16_t* frame)
{
    switch (scene->speedoState)
    {
    case 0:
        if (!scene->isRiding)
            return;
        if (scene->speedoFramesFound)
            XuiElementPlayTimeline(scene->object, scene->speedoFrames[1], scene->speedoFrames[1], scene->speedoFrames[2], 0, 0);
        scene->speedoState = 2;
        break;
    case 1:
        if (scene->isRiding)
            return;
        if (scene->speedoFramesFound)
            XuiElementPlayTimeline(scene->object, scene->speedoFrames[4], scene->speedoFrames[4], scene->speedoFrames[5], 0, 0);
        scene->speedoState = 3;
        break;
    case 2:
        if (WString_Compare(kSpeedoFrames[kSpeedoInDone], frame) == 0)
            scene->speedoState = 1;
        break;
    case 3:
        if (WString_Compare(kSpeedoFrames[kSpeedoOutDone], frame) == 0)
            scene->speedoState = 0;
        break;
    default:
        break;
    }
}
