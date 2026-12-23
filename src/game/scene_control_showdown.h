#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "game/scene_control.h"
#include "game/worlds.h"

class AnimPlayer;
class Animation;
class SelectEffect;
class HavokReferencedObject;
class WorldEntityObject;
struct AnimMixEvent;
struct Entity;
struct Entity_758_D4;
struct ModelInstanceAttachment;

// Type 254: the start menu's house, one attachment per toolbar page. 348 bytes on the Xbox.
struct EntitySceneControlBanjoXHouseInterior : SceneControlObj
{
    AssetId pageCutscenes[7]; // 0x70, the camera cutscene of each state; the root state plays the first
    AssetId leaveAnims[7];    // 0x8C, each attachment's anim as its page is left
    AssetId pickAnims[7];     // 0xA8, and as its page is picked
    ModelInstanceAttachment* attachments[7]; // 0xC4
    WorldEntityObject* house; // 0xE0, the house it made, whose sounds stop as an attachment's anim starts
    AnimPlayer* animPlayers[7]; // 0xE4, each attachment's anim player
    Animation* currentAnims[7]; // 0x100, the anim each last started
    void* animEvents[7];        // 0x11C, their anim event assets
    int32_t showsPicked[7];     // 0x138, set while the attachment shows its page as picked
    SelectEffect* pickedEffect; // 0x154, the effect on the picked attachment
    int32_t pickedPage;         // 0x158, the page whose attachment is picked, -1 for none
};
struct EntitySceneControlBanjoXHouseInteriorParams : SceneControlObjParams
{
    struct Page
    {
        AssetId leaveAnim;  // 0x00, the anim as it's left
        AssetId pickAnim;   // 0x04, and picked
        AssetId animEvents; // 0x08, its events
    };

    AssetId houseAsset;            // 0xA4, the house
    AssetId pageCutscenes[7];      // 0xA8
    AssetId unkC4[7];              // 0xC4, not read
    Page pages[7];                 // 0xE0
    char attachmentNames[7][0x20]; // 0x134, the attachments' names
};
static_assert(sizeof(EntitySceneControlBanjoXHouseInteriorParams) == 0x214);

void EntitySceneControlBanjoXHouseInterior_GetSize(ObjectSizes* sizes);                            // 0x82446908
int32_t EntitySceneControlBanjoXHouseInterior_Init(Object* object, const ObjCreateParams* params); // 0x824469A8
void EntitySceneControlBanjoXHouseInterior_Destroy(Object* object);                                // 0x82446D90
void EntitySceneControlBanjoXHouseInterior_HandleMessage(Object* object, void* message);           // 0x82446E18
void EntitySceneControlBanjoXHouseInterior_Slot5(Object* object, GameWorld* world,
                                                 float frameTime); // 0x82446EB8
// Plays the sound events; the context is a HouseSoundContext.
void EntitySceneControlBanjoXHouseInterior_GetClass_callback_82447238(const AnimMixEvent* event, int32_t index,
                                                                      float time, void* context,
                                                                      int32_t phase); // 0x82447238
const ObjectClass* EntitySceneControlBanjoXHouseInterior_GetClass();                  // 0x82446920

// Type 258: Showdown Town's jinjos and minjos. 160 bytes on the Xbox.
struct EntitySceneControlBanjoXJinjoController : SceneControlObj
{
    AssetId emptyHidingPlace; // 0x70, what's made in place of a hiding place whose minjo is found
    uint8_t unk74[4];
    int32_t freedJinjoCount;    // 0x78, the jinjos freed
    int32_t lockedUpMinjoCount; // 0x7C, the minjos locked up
    int32_t minjoNotes[6];      // 0x80, the notes for each of those
    AssetId allJinjosScript;    // 0x98, the script once all the jinjos are free
    AssetId allMinjosScript;    // 0x9C, and once all the minjos are locked up
};
struct EntitySceneControlBanjoXJinjoControllerParams : SceneControlObjParams
{
    AssetId emptyHidingPlace; // 0xA4
    int32_t minjoNotes[6];    // 0xA8
    AssetId allJinjosScript;  // 0xC0
    AssetId allMinjosScript;  // 0xC4
};
static_assert(sizeof(EntitySceneControlBanjoXJinjoControllerParams) == 0xC8);

void EntitySceneControlBanjoXJinjoController_GetSize(ObjectSizes* sizes);                            // 0x824472B0
int32_t EntitySceneControlBanjoXJinjoController_Init(Object* object, const ObjCreateParams* params); // 0x82447350
void EntitySceneControlBanjoXJinjoController_HandleMessage(Object* object, void* message);           // 0x82447398
// Puts an object that joined the world in the state the player's progress has it in.
void EntitySceneControlBanjoXJinjoController_GetClass_callback_helper(EntitySceneControlBanjoXJinjoController* self,
                                                                      Object* object); // 0x82447568
void EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_82447638(
    EntitySceneControlBanjoXJinjoController* self, Object* minjo); // 0x82447638
void EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_824476E8(
    EntitySceneControlBanjoXJinjoController* self, Object* hidingPlace); // 0x824476E8
// Writes the jinjos' and minjos' states to the player's progress.
void EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_824477A8(
    EntitySceneControlBanjoXJinjoController* self);                    // 0x824477A8
const ObjectClass* EntitySceneControlBanjoXJinjoController_GetClass(); // 0x824472C8

// Type 261: gives what the player's jiggies unlock, with a dialog for each kind. 232 bytes on the Xbox.
struct EntitySceneControlBanjoXShowDownTown : SceneControlObj
{
    struct Reward
    {
        int32_t jiggyCount;  // 0x00, the jiggies it takes
        int32_t unk04;
        int32_t kind;          // 0x08, its kind: 0 a blueprint, 1 a block set, 2 to 4 a flag alone
        uint32_t progressFlag; // 0x0C, the flag
    };

    int32_t rewardStep;        // 0x70, what it's doing
    InlineArray comingRewards; // 0x74, Reward list, those to come
    InlineArray dueRewards;    // 0x88, and those to give
    int32_t jiggyCount;        // 0x9C, the player's jiggies
    int32_t dialogId;          // 0xA0, the dialog up, or -1
    AssetId blockSetDialog;    // 0xA4, the dialog for one block set
    AssetId blockSetsDialog;   // 0xA8, for more
    AssetId blueprintDialog;   // 0xAC, for one blueprint
    AssetId blueprintsDialog;  // 0xB0, for more
    AssetId flagDialog;        // 0xB4, for kinds 2 and 3
    AssetId otherFlagDialog;   // 0xB8, for kind 4
    uint32_t dialogCue;        // 0xBC, the cue as its dialog starts
    uint32_t rewardCue;        // 0xC0, and as block sets or blueprints are given
    int32_t holdsWorldGroups;  // 0xC4, set while it holds the world's counter groups
    int32_t isRunningScript;   // 0xC8, set while a script it started for the player's progress runs
    int32_t hasSoughtBridges;  // 0xCC, set once it has looked for the bridges
    Entity_758_D4* flapBridge;                     // 0xD0, "|REFERENCE_flapbridge|"'s body
    HavokReferencedObject* flapBridgeConstraint;   // 0xD4, its constraint
    void* unkD8;                                   // 0xD8, the constraint's data
    Entity_758_D4* flappyBridge;                   // 0xDC, "|REFERENCE_flappybridge1|"'s
    HavokReferencedObject* flappyBridgeConstraint; // 0xE0
    void* unkE4;                                   // 0xE4
};
struct EntitySceneControlBanjoXShowDownTownParams : SceneControlObjParams
{
    AssetId rewardsAsset;     // 0xA4, the rewards
    AssetId blockSetDialog;   // 0xA8, the dialogs
    AssetId blockSetsDialog;  // 0xAC
    AssetId blueprintDialog;  // 0xB0
    AssetId blueprintsDialog; // 0xB4
    AssetId flagDialog;       // 0xB8
    AssetId otherFlagDialog;  // 0xBC
};
static_assert(sizeof(EntitySceneControlBanjoXShowDownTownParams) == 0xC0);

void EntitySceneControlBanjoXShowDownTown_GetSize(ObjectSizes* sizes);                            // 0x8244EA98
int32_t EntitySceneControlBanjoXShowDownTown_Init(Object* object, const ObjCreateParams* params); // 0x8244EAB0
void EntitySceneControlBanjoXShowDownTown_Destroy(Object* object);                                // 0x8244EC40
void EntitySceneControlBanjoXShowDownTown_Slot5(Object* object, GameWorld* world,
                                                float frameTime);                     // 0x8244EC78
void EntitySceneControlBanjoXShowDownTown_Slot6(Object* object, GameWorld* world);      // 0x8244ED20
void EntitySceneControlBanjoXShowDownTown_HandleMessage(Object* object, void* message); // 0x8244F010
// Moves the rewards the player has the jiggies for to those to give, less any already had.
void EntitySceneControlBanjoXShowDownTown_shared(EntitySceneControlBanjoXShowDownTown* self); // 0x8244F150
void EntitySceneControlBanjoXShowDownTown_GetClass_callback_helper(
    EntitySceneControlBanjoXShowDownTown* self); // 0x8244F260, gives them, a kind at a time
// Places the DLC's portal markers and says so once.
void EntitySceneControlBanjoXShowDownTown_SpawnDlcPortalMarkers(GameWorld* world); // 0x8244F8B0
// Starts the scripts for Goldtt's house and the first item won; whether one is running.
int32_t UsesStr_aid_dialog_banjoxdlc_showdowntown_goldtt(EntitySceneControlBanjoXShowDownTown* self,
                                                         GameWorld* world); // 0x8244F9F0
const ObjectClass* EntitySceneControlBanjoXShowDownTown_GetClass();         // 0x821C7A38
