#include "game/blueprint_save.h"

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <string>

#include "core/frame_timer.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "libraries/xam.h"

namespace
{
BlueprintSaveState g_blueprintSave;
bool g_blueprintSaveMade = false; // bit 1 of dword_82E30B2C
} // namespace

// 0x825EFC00. Sets the state up on first use and has entityStateSaveBlueprint_util_callback run at exit.
BlueprintSaveState* entityStateSaveBlueprint_GetState()
{
    if (!g_blueprintSaveMade)
    {
        g_blueprintSaveMade = true;
        BlueprintSaveState& state = g_blueprintSave;
        for (int i = 0; i < 2; ++i)
        {
            state.freedTimes[i] = 0.0f;
            state.blueprints[i] = nullptr;
            state.blueprintIds[i] = 0;
            state.heldEntities[i] = nullptr;
            state.overwriteSceneIds[i] = -1;
        }
        state.callbackState = nullptr;
        state.savingPlayer = nullptr;
        state.progressSceneId = static_cast<uint32_t>(-1);
        state.saveFinished = 0;
        state.saveSucceeded = 0;
        state.isIdle = 1;
        std::atexit(entityStateSaveBlueprint_util_callback);
    }
    return &g_blueprintSave;
}

// 0x82D01378. Closes the state's scene and frees each local player's block.
void entityStateSaveBlueprint_util_callback()
{
    BlueprintSaveState& state = g_blueprintSave;
    if (state.callbackState)
        *state.callbackState = 0;
    state.isIdle = 1;
    if (state.progressSceneId != static_cast<uint32_t>(-1))
    {
        const uint32_t scene = state.progressSceneId;
        App_CloseScene(g_app, &scene, 1);
    }
    for (uint32_t slot = 0; slot < 2; ++slot)
        Common_util_825EF778(&state, Session_GetLocalPlayerInSlot(slot, false));
}

// 0x825EF778. Frees the player's block, letting go of what it held on its entity, and forgets the entity.
void Common_util_825EF778(BlueprintSaveState* state, Profile* player)
{
    const uint32_t slot = Player_SlotFromController(player);
    state->blueprintIds[slot] = 0;
    if (state->blueprints[slot])
    {
        --state->heldEntities[slot]->body->noInputCount;
        state->freedTimes[slot] = Time_SinceStartup();
        Mem_Free(state->blueprints[slot]);
        state->blueprints[slot] = nullptr;
    }
    state->heldEntities[slot] = nullptr;
}

// 0x825EFE80. Once a save has finished, tells the player how it went and closes the load-vehicle display.
void entityStateSaveBlueprint_UpdateSaveResult(BlueprintSaveState* state)
{
    if (!state->saveFinished)
        return;
    char16_t text[2048] = {};
    if (state->progressSceneId != static_cast<uint32_t>(-1))
    {
        const uint32_t scene = state->progressSceneId;
        App_CloseScene(g_app, &scene, 1);
        state->progressSceneId = static_cast<uint32_t>(-1);
    }
    GameText_GetIngame(state->saveSucceeded ? "blueprints_saved" : "saving_failed_title", text, 2048, 1);
    Common_util_8255A9D8(state->savingPlayer, text, "ok", 0, 0, 0, 0, 0);
    Common_util_825EF778(state, state->savingPlayer);
    IngameView_CloseLoadVehicle(state->savingPlayer);
    state->saveSucceeded = 0;
    state->saveFinished = 0;
    state->isIdle = 1;
}

// 0x825F8FE0. Copies the source's blueprint into a new buffer and, when it has a name, writes it in and marks it.
bool UsesStr_garage_loctext_callback_callback(uintptr_t source, void** data, uint32_t* size)
{
    const auto* const from = reinterpret_cast<const BlueprintSaveSource*>(source);
    const uint32_t length = from->size;
    *data = Mem_Alloc(length);
    *size = length;
    auto* const out = static_cast<uint8_t*>(*data);
    std::memset(out, 0, length);
    std::memcpy(out, from->blueprint, length);
    if (from->name)
    {
        std::memcpy(out + 0x20, from->name, 0x40);
        out[0x78] = 1;
    }
    return true;
}

// 0x825F94B8. Saves the blueprint under the id, tagged with the vehicle save tag and its name; waits for the write.
bool UsesStr_garage_loctext_callback_helper_825F94B8(const void* data, uint32_t size, const AssetId* id,
                                                     const char16_t* name, Profile* player)
{
    const BlueprintSaveSource source = {data, size, name};
    char16_t text[2048] = {};
    GameText_GetIngame("loadvehicledisplay_vehiclesavetag", text, 2048, 1);
    char16_t tag[128];
    WString_Printf(tag, 128, u"%s%s", text, name);
    return Storage_SaveAssetSync(id, reinterpret_cast<const wchar_t*>(tag), reinterpret_cast<uintptr_t>(&source),
                                 UsesStr_garage_loctext_callback_callback, player);
}

// 0x825F9060
bool UsesStr_player_callback(uintptr_t blueprint, void** data, uint32_t* size)
{
    const auto* const from = reinterpret_cast<const VehicleBlueprint*>(blueprint);
    const uint32_t length = from->blockCount * sizeof(VehicleBlueprintBlock) + offsetof(VehicleBlueprint, blocks);
    *data = Mem_Alloc(length);
    *size = length;
    std::memcpy(*data, from, length);
    return true;
}

// 0x825F9330
bool UsesStr_player_825F9330(VehicleBlueprint* blueprint, const AssetId* id, const char16_t* name, Profile* player,
                             int32_t sync, void (*callback)(IoResult*, void*), void* userData)
{
    constexpr uint32_t kNameBytes = sizeof(blueprint->name);
    char16_t text[2048] = {};
    GameText_GetIngame("loadvehicledisplay_vehiclesavetag", text, 2048, 1);
    char16_t tag[128];
    WString_Printf(tag, 128, u"%s%s", text, name);
    if (name)
    {
        if (name[0])
        {
            std::memcpy(blueprint->name, name, kNameBytes);
            blueprint->nameIsText = 1;
        }
        else
        {
            char gamertag[0x40];
            if (j_XamUserGetName(0, gamertag, sizeof(gamertag)))
            {
                std::strncpy(gamertag, "player", sizeof(gamertag));
                gamertag[sizeof(gamertag) - 1] = 0;
            }
            String_Printf(blueprint->name, kNameBytes, "-- %s --", gamertag);
            blueprint->nameIsText = 0;
        }
    }
    if (!sync)
        return Storage_SaveAssetAsync(id, reinterpret_cast<const wchar_t*>(tag), reinterpret_cast<uintptr_t>(blueprint),
                                      UsesStr_player_callback, callback, userData, player, false);
    if (!*id)
        return false;
    return Group8221A350(id, reinterpret_cast<uintptr_t>(blueprint), UsesStr_player_callback);
}

// 0x825F8F80
bool Group8221A350_825F8F80(uintptr_t vehicle, void** data, uint32_t* size)
{
    auto* const from = reinterpret_cast<Entity*>(vehicle);
    const uint32_t length = from->blockCount * sizeof(VehicleBlueprintBlock) + offsetof(VehicleBlueprint, blocks);
    *data = Mem_Alloc(length);
    *size = length;
    std::memset(*data, 0, length);
    UsesStr_player(from, static_cast<VehicleBlueprint*>(*data));
    return true;
}

// 0x825F9150. UIString_FromName widens the player's name as std::wstring's range constructor.
bool Vehicle_SaveToStorage(Entity* vehicle, const AssetId* id, const char16_t* name, Profile* player, int32_t sync,
                           void (*callback)(IoResult*, void*), void* userData)
{
    constexpr uint32_t kSaveAchievementCounter = 1;
    constexpr int32_t kSaveAchievementCount = 20;
    constexpr uint32_t kSaveAchievement = 42;
    char16_t text[2048] = {};
    char16_t vehicleName[256] = {};
    GameText_GetIngame("loadvehicledisplay_vehiclesavetag", text, 2048, 1);
    bool blank = true;
    for (const char16_t* c = name; c && *c; ++c)
    {
        if (!std::iswspace(*c))
        {
            blank = false;
            break;
        }
    }
    if (blank)
    {
        const std::u16string widened(player->userName.begin(), player->userName.end());
        WString_CopyS(vehicleName, std::size(vehicleName), widened.c_str());
    }
    else
    {
        WString_CopyS(vehicleName, std::size(vehicleName), name);
    }
    char16_t tag[128];
    WString_Printf(tag, 128, u"%s%s", text, vehicleName);
    WString_CopyS(vehicle->displayName, std::size(vehicle->displayName), vehicleName);
    if (sync)
        return *id && Group8221A350(id, reinterpret_cast<uintptr_t>(vehicle), Group8221A350_825F8F80);
    int32_t& saves = player->counters[kSaveAchievementCounter];
    ++saves;
    Player_NoteProgressTime(player);
    if (static_cast<uint32_t>(saves) >= kSaveAchievementCount)
        Player_AwardAchievement(player, kSaveAchievement);
    return Storage_SaveAssetAsync(id, reinterpret_cast<const wchar_t*>(tag), reinterpret_cast<uintptr_t>(vehicle),
                                  Group8221A350_825F8F80, callback, userData, player, false);
}

namespace
{
// 0x820FFC88: per kind, the garage loctext keys for the question, its two buttons and the guest's warning.
struct GarageConfirmKeys
{
    char text[32];
    char confirm[32];
    char cancel[32];
    char guest[32];
};

constexpr GarageConfirmKeys kGarageConfirmKeys[] = {
    {"blueprintsdisplay_loadconfirm", "confirm", "cancel", ""},
    {"blueprintsdisplay_saveconfirm", "confirm", "cancel", "blueprintsdisplay_guestsave"},
    {"blueprintsdisplay_deleteconfirm", "confirm", "cancel", "blueprintsdisplay_guestdelete"},
};
} // namespace

// 0x82559FF8. The garage question for kind 0 (load), 1 (save) or 2 (delete) and its button labels. For a guest
// player with guestText, also the warning naming their sponsor; true when there is one.
bool UsesStr_garage_loctext_82559FF8(int32_t kind, char16_t* text, const char** confirm, const char** cancel,
                                     char16_t* guestText, int32_t capacity, Profile* player)
{
    bool result = false;
    const GarageConfirmKeys& keys = kGarageConfirmKeys[kind];
    AssetId id;
    NamedAssets_Find("garage_loctext", &id);
    LocTextReader reader;
    LocTextReader_Open(&reader, &id, "garage");
    LocTextReader_Get(&reader, keys.text, text, capacity, 1);
    *confirm = keys.confirm;
    *cancel = keys.cancel;
    if (guestText && player->isGuest)
    {
        char16_t format[2048];
        LocTextReader_Get(&reader, keys.guest, format, capacity, 1);
        result = format[0] != 0;
        Profile* const sponsor = player->sponsorPad == 255 ? g_session.players[0] : Profile_FindLocal(player->sponsorPad);
        // The sponsor's name is narrow: each "%s" becomes "%S".
        const size_t length = std::char_traits<char16_t>::length(format);
        for (size_t i = 1; i < length; ++i)
        {
            if (format[i - 1] == u'%' && format[i] == u's')
                format[i] = u'S';
        }
        WString_Printf(guestText, static_cast<size_t>(capacity), format, sponsor->userName.c_str());
    }
    if (reader.data)
        Asset_Release(reader.data);
    return result;
}
