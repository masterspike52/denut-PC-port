#pragma once

#include <cstdint>

#include "core/asset_id.h"

// One entry of a game asset ref table; 68 bytes.
struct NamedAsset
{
    char name[64];
    AssetId id; // 0x40
};

// 16 bytes on the Xbox. A loaded game asset ref table; later tables are linked in after the first.
struct NamedAssetTable
{
    NamedAssetTable* prev;
    NamedAssetTable* next;
    uint32_t count;
    NamedAsset* entries; // the table asset's data
};

extern NamedAssetTable* g_namedAssetTables; // the first table added
extern uint32_t g_demoFlag[3];              // the demo flag asset's data; [0] is set for demo builds

// Level and script assets LevelIds_Init looks up by name.
extern AssetId g_frontendLevelId;         // "frontend"
extern AssetId g_mainMenuSceneId;         // "retail_mainmenu_scene"
extern AssetId g_klungosArcadeLevelId;    // aid_script_banjox_showdowntown_klungosarcade
extern AssetId g_startIntroLevelId;       // "start_intro"
extern AssetId g_garageLevelId;           // "garage"
extern AssetId g_timeOfDaySettingsId;     // "timeofdaysettings"
extern AssetId g_mpFrontendLevelId;       // "multiplayer_frontend"
extern AssetId g_hubWorldLevelId;         // "hubworld"
extern AssetId g_noPartsWarningId;        // "warning_no_parts"
extern AssetId g_dlcTestTrackLevelId;     // "dlc_singleplayertesttrack"
extern AssetId g_benHurdleChallengeId;    // "ben_hurdle_challenge"
extern AssetId g_chariotsRaceChallengeId; // "chariots_race_challenge"
extern AssetId g_dlcMpGameIds[7]; // "dlc_mpgame1" to "dlc_mpgame7"

bool NamedAssets_Find(const char* name, AssetId* id);                         // 0x82223868
void NamedAssets_AddTable(const AssetId* id);                                 // 0x82332680
const AssetId* AidList_Next(const AssetId* const* list, const AssetId* current); // 0x8228EA28
void GameAssetRefs_Load();                                                    // 0x823324E8
void LevelIds_Init();                                                         // 0x82547BA0
bool Level_IsTransition(const AssetId* id);                                   // 0x821D4068
bool Level_IsMainMenu(const AssetId* id);                                     // 0x825482B0
bool Common_util_825481D8(const AssetId* id);                                 // 0x825481D8
