#include "game/named_assets.h"

#include <cstring>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/asset_bundle.h"
#include "platform/platform.h"

NamedAssetTable* g_namedAssetTables; // 0x82DF1CD8
uint32_t g_demoFlag[3];              // 0x82E198A4

AssetId g_frontendLevelId;         // 0x82E10200
AssetId g_mainMenuSceneId;         // 0x82E10204
AssetId g_klungosArcadeLevelId;    // 0x82E10208
AssetId g_startIntroLevelId;       // 0x82E1020C
AssetId g_garageLevelId;           // 0x82E10210
AssetId g_timeOfDaySettingsId;     // 0x82E10214
AssetId g_mpFrontendLevelId;       // 0x82E10218
AssetId g_hubWorldLevelId;         // 0x82E1021C
AssetId g_noPartsWarningId;        // 0x82E10220
AssetId g_dlcTestTrackLevelId;     // 0x82E10224
AssetId g_benHurdleChallengeId;    // 0x82E10228
AssetId g_chariotsRaceChallengeId; // 0x82E1022C
AssetId g_dlcMpGameIds[7];         // 0x82E10230

// 0x82223868. Searches every table in order; a miss sets *id to 0.
bool NamedAssets_Find(const char* name, AssetId* id)
{
    for (const NamedAssetTable* table = g_namedAssetTables; table; table = table->next)
    {
        for (uint32_t i = 0; i < table->count; ++i)
        {
            if (std::strcmp(table->entries[i].name, name) == 0)
            {
                *id = table->entries[i].id;
                return true;
            }
        }
    }
    *id = 0;
    return false;
}

// 0x82332680. The table asset stays loaded for the rest of the run.
void NamedAssets_AddTable(const AssetId* id)
{
    void* data = Asset_Get(id, 0);
    if (!data)
        return;

    const uint32_t size = Asset_GetSize(data);
    auto* table = static_cast<NamedAssetTable*>(Mem_Alloc(sizeof(NamedAssetTable)));
    table->entries = static_cast<NamedAsset*>(data);
    table->prev = nullptr;
    table->next = nullptr;
    table->count = size / sizeof(NamedAsset);

    if (NamedAssetTable* head = g_namedAssetTables)
    {
        NamedAssetTable* next = head->next;
        head->next = table;
        table->prev = head;
        table->next = next;
        if (next)
            next->prev = table;
    }
    else
    {
        g_namedAssetTables = table;
    }
}

// 0x8228EA28. Walks a zero-terminated id list: the entry after current, or the first when current is null.
const AssetId* AidList_Next(const AssetId* const* list, const AssetId* current)
{
    const AssetId* entry = *list;
    if (!entry)
        return nullptr;
    if (!current)
        return entry;

    while (entry && !Movie_SameAsset(current, entry))
        entry = entry[1] ? entry + 1 : nullptr;
    if (!entry)
        return nullptr;
    return entry[1] ? entry + 1 : nullptr;
}

// 0x823324E8
void GameAssetRefs_Load()
{
    const AssetId demoFlag = AssetId_FromName("aid_misc_common_gameassetref_demoflag", 0);
    const AssetId demo = AssetId_FromName("aid_misc_common_gameassetref_demo", 0);
    const AssetId defaults = AssetId_FromName("aid_misc_common_gameassetref_default", 0);
    const AssetId dlcRefs = AssetId_FromName("aid_aidlist_banjoxdlc_gameassetrefs", 0);
    const AssetId pixelShaders = AssetId_FromName("aid_misc_banjoxdlc_gameassetref_pixelshaders", 0);
    const AssetId vertexShaders = AssetId_FromName("aid_misc_banjoxdlc_gameassetref_vertexshaders", 0);

    Game_LoadCommonBundles();
    NamedAssets_AddTable(&pixelShaders);
    NamedAssets_AddTable(&vertexShaders);

    // The flag asset is never released.
    if (const void* flag = Asset_Get(&demoFlag, 0))
        std::memcpy(g_demoFlag, flag, sizeof(g_demoFlag));
    if (void* file = platform::FileOpen("GAME:\\isdemobuild", platform::FileMode::Read))
    {
        platform::FileClose(file);
        g_demoFlag[0] = 1;
    }
    if (g_demoFlag[0])
        NamedAssets_AddTable(&demo);
    NamedAssets_AddTable(&defaults);

    // Each table the DLC id list names; the list is walked from its start for every entry.
    const AssetId* list = static_cast<const AssetId*>(Asset_Get(&dlcRefs, 0));
    uint32_t count = 0;
    for (const AssetId* entry = list; entry; entry = AidList_Next(&list, entry))
        ++count;
    for (uint32_t i = 0; i < count; ++i)
    {
        const AssetId* entry = list;
        for (uint32_t step = 0; step < i; ++step)
            entry = AidList_Next(&list, entry);
        NamedAssets_AddTable(entry);
    }
    if (list)
        Asset_Release(const_cast<AssetId*>(list));
}

// 0x82547BA0
void LevelIds_Init()
{
    NamedAssets_Find("frontend", &g_frontendLevelId);
    NamedAssets_Find("retail_mainmenu_scene", &g_mainMenuSceneId);
    NamedAssets_Find("start_intro", &g_startIntroLevelId);
    NamedAssets_Find("garage", &g_garageLevelId);
    NamedAssets_Find("timeofdaysettings", &g_timeOfDaySettingsId);
    NamedAssets_Find("multiplayer_frontend", &g_mpFrontendLevelId);
    NamedAssets_Find("hubworld", &g_hubWorldLevelId);
    NamedAssets_Find("dlc_singleplayertesttrack", &g_dlcTestTrackLevelId);
    NamedAssets_Find("dlc_mpgame1", &g_dlcMpGameIds[0]);
    NamedAssets_Find("dlc_mpgame2", &g_dlcMpGameIds[1]);
    NamedAssets_Find("dlc_mpgame3", &g_dlcMpGameIds[2]);
    NamedAssets_Find("dlc_mpgame4", &g_dlcMpGameIds[3]);
    NamedAssets_Find("dlc_mpgame5", &g_dlcMpGameIds[4]);
    NamedAssets_Find("dlc_mpgame6", &g_dlcMpGameIds[5]);
    NamedAssets_Find("dlc_mpgame7", &g_dlcMpGameIds[6]);
    NamedAssets_Find("ben_hurdle_challenge", &g_benHurdleChallengeId);
    NamedAssets_Find("chariots_race_challenge", &g_chariotsRaceChallengeId);
    NamedAssets_Find("warning_no_parts", &g_noPartsWarningId);
    g_klungosArcadeLevelId = AssetId_FromName("aid_script_banjox_showdowntown_klungosarcade", 0);
}

// 0x821D4068. True for "frontend", the logo sequence and the first attract sequence.
bool Level_IsTransition(const AssetId* id)
{
    static const AssetId s_introSequenceIds[2] = { // 0x82E29638
        AssetId_FromName("aid_script_banjox_ui_frontend_logosequence", 0),
        AssetId_FromName("aid_script_banjox_ui_frontend_attractsequence1", 0),
    };
    if (Movie_SameAsset(&g_frontendLevelId, id))
        return true;
    for (const AssetId& sequence : s_introSequenceIds)
    {
        if (Movie_SameAsset(&sequence, id))
            return true;
    }
    return false;
}

// 0x825481D8. True for "hubworld" and for the four levels "timeofdaysettings" lists, 0x50 bytes apart.
bool Common_util_825481D8(const AssetId* id)
{
    constexpr int kTimeOfDayLevels = 4;
    constexpr size_t kTimeOfDayStride = 0x50;

    if (g_hubWorldLevelId && Movie_SameAsset(&g_hubWorldLevelId, id))
        return true;
    if (!g_timeOfDaySettingsId)
        return false;
    auto* const settings = static_cast<uint8_t*>(Asset_Get(&g_timeOfDaySettingsId, 0));
    bool found = false;
    if (id && *id)
    {
        for (int i = 0; i < kTimeOfDayLevels && !found; ++i)
            found = Movie_SameAsset(id, settings + i * kTimeOfDayStride);
    }
    Asset_Release(settings);
    return found;
}

// 0x825482B0. Compares against aid_script_banjox_ui_frontend_credits.
bool Level_IsMainMenu(const AssetId* id)
{
    static const AssetId s_creditsLevelId = AssetId_FromName("aid_script_banjox_ui_frontend_credits", 0); // 0x82E29640
    return Movie_SameAsset(&s_creditsLevelId, id);
}
