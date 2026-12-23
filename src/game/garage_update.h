#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

struct Challenges;
struct Cutscene;
struct Entity;
struct InlineArray;
struct IoResult;
struct Profile;
struct VehicleEditorParams;
struct GameWorld;
struct UIManager;

// What the pit stop makes its garage from: the part of its params past its own, 124 bytes.
struct ChallengesParams
{
    AssetId fallbackBlueprints[2];  // 0x00, per player slot, a blueprint id: the garage's 0x184
    AssetId locText;                // 0x08, the "garage" loctext
    uint32_t unk0C;                 // 0x0C
    AssetId paintSets;              // 0x10, a table laid out as GarageTutorialEntry, each asset a list of paints
    AssetId blockSpawnEffect;       // 0x14, 0x134
    AssetId takeBackEffect;         // 0x18, 0x138
    AssetId showsBlockGoal;         // 0x1C, 0x13C
    AssetId blueprintSpawnEffect;   // 0x20, 0x140
    int32_t unk24[3];               // 0x24, 0x18C before it's packed
    AssetId hints;                  // 0x30, the hints
    AssetId firstVisitDialog;       // 0x34, 0x124
    AssetId secondVisitDialog;      // 0x38, 0x128
    AssetId tutorials;              // 0x3C, 0x130
    AssetId firstPageCutscenes[5];  // 0x40, 0x148's first cutscenes, for the pages 0, 4, 3, 1 and 2
    AssetId secondPageCutscenes[5]; // 0x54, and the second ones
    uint32_t cues[4];               // 0x68, 0x170 to 0x17C
    float cueVolume;                // 0x78, 0x180
};
static_assert(sizeof(ChallengesParams) == 0x7C);

// Port-only: a garage function as a message box's callback, its data the garage.
template <bool (*Function)(Challenges*, Profile*)>
bool GarageCallback(void* garage, Profile* player)
{
    return Function(static_cast<Challenges*>(garage), player);
}

// Makes the pit stop's garage with an editor per player slot; the pit stop sets its world.
Challenges* EntityAvatarPitStop_CreateGarage(const ChallengesParams* params, const VehicleEditorParams* editorParams,
                                             Entity* pitStop); // 0x824EBCF0
// The garage's step: what opens, what leaves, then each player's mode, camera and tutorial.
void UsesStr_blueprintsdisplay_newconfirm(Challenges* garage, GameWorld* world); // 0x824EC7C0
// Its second step: the editors', and the bench vehicle's place in the test track.
void EntityAvatarPitStop_GetClass_callback_helper(Challenges* garage, GameWorld* world); // 0x824ECFB0
void EntityAvatarPitStop_HandleGarageMessage(Challenges* garage, const void* message, Profile* player); // 0x824EDC10

// Moves the player's camera towards the slot's cameraPosition and cameraTarget, keeping it off the bench vehicle and
// above the floor.
void UsesStr_blueprintsdisplay_newconfirm_helper(Challenges* garage, Profile* player,
                                                 GameWorld* world); // 0x824E9CB0
void EntityAvatarPitStop_GetClass_callback_helper_824EA158(Challenges* garage, Profile* player,
                                                           GameWorld* world); // 0x824EA158, finds floorHeight
void UsesStr_blueprintsdisplay_newconfirm_helper_824EA360(Challenges* garage, Profile* player,
                                                          GameWorld* world); // 0x824EA360, the exit mode's step
void UsesStr_blueprintsdisplay_newconfirm_helper_824EAC50(Challenges* garage, Profile* player,
                                                          float time); // 0x824EAC50, the page's cutscenes
// Takes the vehicle off the slot's otherVehicles; whether it was there.
bool EntityAvatarPitStop_util_824EAF98(Challenges* garage, Profile* player, const Entity* vehicle); // 0x824EAF98
void UsesStr_blueprintsdisplay_newconfirm_helper_824ED498(Challenges* garage, Profile* player); // 0x824ED498, mode 9
void UsesStr_garage_player_d_helper(Challenges* garage); // 0x824ED540, the pit stop model's points
void EntityAvatarPitStop_util_824ED9B0(Challenges* garage, Profile* player); // 0x824ED9B0, the player is out of it
void EntityAvatarPitStop_GetClass_callback_helper_824EDA88(Challenges* garage, Profile* player,
                                                           Entity* entity); // 0x824EDA88, the entity left the world
void UsesStr_Container_GarageModeDisplay(Challenges* garage, Profile* player); // 0x824EDE38, opens it
bool UsesStr_blueprintsdisplay_newconfirm_callback_824EFAE8(Challenges* garage, Profile* player); // 0x824EFAE8
// 0x824EFB68. Counts the bench vehicle's block groups and flashes them one after the other.
void UsesStr_blueprintsdisplay_newconfirm_helper_824EFB68(Challenges* garage, Profile* player, float time);
void UsesStr_Container_GarageModeDisplay_helper_824EFD70(Challenges* garage, Profile* player); // 0x824EFD70
void Group8221EEB8_824F00B0(Challenges* garage, int32_t on); // 0x824F00B0, the garage's light or the world's again
void Group8221A350_824F0810(Challenges* garage, Profile* player); // 0x824F0810
// 0x824F1838, mode 2's step
void UsesStr_blueprintsdisplay_newconfirm_helper_824F1838(Challenges* garage, Profile* player);
void Group824FB820();                                // 0x824FB820, makes each listed block's model
bool Group8221A350_82555F50(Profile* player);        // 0x82555F50, whether the garage scene is coming or going
// Whether each block group of the vehicle is joined to the first through blocks that connect it.
bool UsesStr_blueprintsdisplay_newconfirm_helper_825D99E0(Entity* vehicle); // 0x825D99E0
bool UsesStr_blueprintsdisplay_newconfirm_helper_825D9B30(int32_t from, int32_t to, const InlineArray* pairs,
                                                          InlineArray* visited); // 0x825D9B30
// Centres the vehicle on its cells and those of what is held at the cell with the turn.
void UsesStr_blueprintsdisplay_newconfirm_helper_825E8008(Entity* vehicle, Entity* held, const uint32_t* cell,
                                                          const Vec4* turn); // 0x825E8008
void UsesStr_blueprintsdisplay_newconfirm_helper_822D5AB8(Cutscene* cutscene, const Vec4* position); // 0x822D5AB8
void UsesStr_Container_GarageModeDisplay_helper(UIManager* manager); // 0x824D0C48, deletes three classes of objects

// Leaving the garage (garage_leave.cpp).
bool EntityAvatarPitStop_PromptLeaveDiscardVehicleNoSeat(Challenges* garage, Profile* player); // 0x824ED348
void UsesStr_custom(Challenges* garage, Profile* player);              // 0x824EE388, for the level it came from
void UsesStr_mpfrontend_showmenu(Challenges* garage, Profile* player); // 0x824EE710, for the same world
void UsesStr_custom_824EEC60(Challenges* garage, Profile* player);     // 0x824EEC60, with the vehicle still to place
bool EntityAvatarPitStop_OnLeaveDiscardVehicleConfirm(Challenges* garage, Profile* player);  // 0x824EF098
bool EntityAvatarPitStop_PromptLeaveDiscoMultiplayer(Challenges* garage, Profile* player);   // 0x824EF0C8
bool EntityAvatarPitStop_PromptLeaveNoVehicle(Challenges* garage, Profile* player);          // 0x824EF1A0
bool UsesStr_blueprintsdisplay_newconfirm_callback(Challenges* garage, Profile* player);     // 0x824EF290
bool UsesStr_leavenosave_callback(Challenges* garage, Profile* player);                      // 0x824EF470
int32_t UsesStr_leavenosave_callback_824EF4E8(void* data, const uint32_t* blueprint, uint32_t price,
                                              int32_t closed);              // 0x824EF4E8, a blueprint was picked
void UsesStr_leavenosave_callback_824EF648(bool accepted, void* data);     // 0x824EF648, its name was typed
bool UsesStr_leavenosave_callback_824EF858(void* data, Profile* owner);    // 0x824EF858
bool Group8221A350_824EF8D8(Challenges* garage, Profile* player);          // 0x824EF8D8, saves it
bool UsesStr_leavenosave_callback_824EF9E0(void* data, Profile* owner);    // 0x824EF9E0
bool UsesStr_leavenosave_callback_824EFA70(Challenges* garage, Profile* player); // 0x824EFA70
// The level's type 1 element for the vehicle's kind.
void UsesStr_mpfrontend_showmenu_helper_824EFEC8(const Entity* vehicle, const GameWorld* world, Vec4* position,
                                                 float* angles); // 0x824EFEC8
void EntityAvatarPitStop_PromptLeaveNoSave(Challenges* garage, Profile* player); // 0x824EFFC0
void UsesStr_leavenosave_callback_824F0068(IoResult* result, void* garage);      // 0x824F0068, the save is done
bool UsesStr_mpfrontend_showmenu_helper(Vec4* out, const Vec4& position); // 0x824CFD88, the nearest party spawn point
void EntityAvatarPitStop_ShowLeaveNoSavePrompt(Profile* player, const char16_t* text, void* exitData, void* cancelData,
                                               void* saveData); // 0x8255ABD8

// The garage's tutorials (garage_tutorial.cpp): a list of steps the slot's tutorialStep goes through.
// Whether the tutorial wants the block at the cell with the turn.
bool UsesStr_enter_parts_helper_824F0C00(Challenges* garage, Profile* player, const uint32_t* cell,
                                         int32_t turn);                        // 0x824F0C00
bool UsesStr_enter_parts_helper_824F0CF0(Challenges* garage, Profile* player); // 0x824F0CF0, it's where it's wanted
void EntityAvatarPitStop_UpdateGarageTutorial(Challenges* garage, Profile* player,
                                              GameWorld* world);        // 0x824F0DA0
bool UsesStr_tutorial_quit_helper(Challenges* garage, Profile* player); // 0x824F10C8, step 0: pick a block
bool UsesStr_tutorial_quit_helper_824F12D8(Challenges* garage, Profile* player,
                                           GameWorld* world); // 0x824F12D8, step 3: a dialog for a time
bool UsesStr_tutorial_quit_helper_824F1410(Challenges* garage, Profile* player,
                                           GameWorld* world); // 0x824F1410, step 7: a movie until A
bool UsesStr_tutorial_quit_helper_824F1520(Challenges* garage, Profile* player); // 0x824F1520, step 4: place it
bool UsesStr_tutorial_quit_helper_824F1740(Challenges* garage, Profile* player); // 0x824F1740, step 2: an exit page
bool EntityAvatarPitStop_OnTutorialQuitConfirm(Challenges* garage, Profile* player); // 0x824F1810
