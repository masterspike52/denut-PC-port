#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct ChallengeStartDisplay;
struct Entity;
struct Profile;

// The E3 demo's challenges, each with whether its vehicle comes from g_e3TestVehicles or g_e3BanjolandVehicles.
struct E3DemoChallenge // 0x82E29220
{
    AssetId challenge; // 0x00, the challenge
    uint32_t usesTestVehicles; // 0x04
};
extern E3DemoChallenge g_e3Challenges[4]; // its static initializer is 0x82CF1FA8
extern AssetId g_e3TestVehicles[9];       // 0x82CF20E8's: three E3 test vehicles, then the user slots
extern AssetId g_e3BanjolandVehicles[9];  // 0x82CF21D0's: three Banjoland vehicles, then the user slots
extern uint32_t g_e3UsesTestVehicles;     // the demo challenge's E3 entry's, picks its vehicles' table
struct RecursiveLock;
struct ReplayAlbumEntryInfo;
extern RecursiveLock g_challengeStartLock;               // guards g_challengeStartDisplay and what the album hands it
extern ChallengeStartDisplay* g_challengeStartDisplay; // the display that's up, for the album's callback

int32_t ChallengeStartDisplay_c_CreateInstance(void* object, void** instance); // 0x825AC0D0
void ChallengeStartDisplay_c_LocalizeTexts(ChallengeStartDisplay* display);    // 0x825AE540
// The album's answer about an entry, kept for the next frame when the display is still the one up.
void ChallengeStartDisplay_c_OnReplayInfoLoaded(void* display, ReplayAlbumEntryInfo* info); // 0x825AE760

// Fills the display from the challenge's records; online from the multiplayer game. Offline, opensWithDialog set opens
// with the record's dialog rather than the button bar.
void ChallengeStartDisplay_c_SetChallenge(ChallengeStartDisplay* display, const AssetId* id, bool opensWithDialog); // 0x825AD538

// The updatesAvatar argument set takes the player's avatar along; endsCover set first ends ChallengeStartDisplay_c_SetPreviewCovered's cover.
void ChallengeStartDisplay_c_SetSelectedVehicle(ChallengeStartDisplay* display, const AssetId* id, int32_t updatesAvatar,
                                                int32_t endsCover); // 0x825AD278
void ChallengeStartDisplay_c_SetStep(ChallengeStartDisplay* display, int32_t step); // 0x825AE1E8
// The scene's OnNavigate: the element, or from without one. Focusing a button queues its instruction dialog.
void* ChallengeStartDisplay_c_FilterNavigation(ChallengeStartDisplay* display, void* element, void* from); // 0x825AD0B0
// Up raises the cover over the vehicle preview, else lowers it; uncovered, it makes a new preview.
void ChallengeStartDisplay_c_SetPreviewCovered(ChallengeStartDisplay* display, int32_t up); // 0x825ADD90
void ChallengeStartDisplay_c_StartTimer(ChallengeStartDisplay* display, bool pick); // 0x825AE470
void ChallengeStartDisplay_c_OnTimeUp(Profile* player, void* data); // 0x825AE918, data is the display
void ChallengeStartDisplay_c_QueueIntroDialog(ChallengeStartDisplay* display); // 0x822661D8
struct GameWorld;
struct ChallengeGameRecord;
// The scene's OnPressing: a pressed button's action; 1 while a dialog or the timer holds it, else 0.
int32_t ChallengeStartDisplay_c_OnPressing(ChallengeStartDisplay* display, void* element, int32_t unk,
                                          uint8_t user); // 0x825ACCE0
// The load vehicle scene's choice: a blueprint is copied to the player's reserved challenge slot and selected.
int32_t ChallengeStartDisplay_c_OnVehicleChosen(void* data, const uint32_t* blueprint, uint32_t price,
                                                int32_t closed); // 0x825AE7C0
// Shows the objectives dialog, or with alwaysShows clear skips to the next step once the player has the record's flag.
void ChallengeStartDisplay_c_ShowObjectives(ChallengeStartDisplay* display, int32_t alwaysShows); // 0x825ADFC8
// Step 2 in the demo or once the player has the record's vehicle dialog flag, else step 1.
void ChallengeStartDisplay_c_StartIntroUnlessSeen(ChallengeStartDisplay* display); // 0x825AE158
// Takes the player to the garage with the avatar's vehicle; 0 when it doesn't load a level.
bool World_SendPlayerToGarage(GameWorld* world, Entity* entity, Profile* player); // 0x82547F10
// Sets the avatar's fallbackBlueprintId to selectedVehicle and shows it on its player's display, then its blueprintId
// to savedVehicle; either may be null.
void Entity_SetVehicleBlueprints(Entity* entity, const AssetId* savedVehicle, const AssetId* selectedVehicle); // 0x823D0BD0
