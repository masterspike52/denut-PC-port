#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/camera.h"
#include "game/localization.h"

struct Array;
struct Cutscene;
struct Entity;
struct IoResult;
struct LevelDialogHint;
struct Profile;
struct VehicleEditor; // 0x8262D128
struct GameWorld;
struct VehicleBlueprint;
struct WorldPad;

// One player slot's part of the pit stop garage, 0x3E0 bytes at 0x190 on the Xbox; offsets are within it.
struct GaragePlayerSlot
{
    Vec4 entityPosition;   // 0x00, the entity's position Garage_BeginEntering took
    Vec4 takenPosition;    // 0x10, the same, copied through
    float entityAngles[3]; // 0x20, its angles
    float takenAngles[3];  // 0x2C, its angles as Entity_GetWorldAngles gave them
    uint8_t unk38[8];
    Vec4 cameraPosition;         // 0x40, where the garage camera goes
    Vec4 cameraTarget;           // 0x50, what it looks at
    float cameraAngles[3];       // 0x60, the camera's angles while usesCameraAngles is set
    int32_t usesCameraAngles;    // 0x6C
    int32_t cameraWasMoved;      // 0x70, set once cameraPosition and cameraTarget are new
    int32_t modeTakesInput;      // 0x74, set while the mode takes the pad
    int32_t wasThereAtStart;     // 0x78, set when its player was there as the garage was made
    float cameraDistance;        // 0x7C, the camera's distance
    float stickHeldAcross;       // 0x80, 1 while the right stick is held across
    float stickHeldUpDown;       // 0x84, and up or down
    int32_t cameraPitchStep;     // 0x88, the camera's pitch step, 0 to 4
    uint32_t cameraYawStep;      // 0x8C, its yaw step, 0 to 3
    uint32_t cameraDistanceStep; // 0x90, its distance step, 0 to 2
    int32_t cameraIsMoving;      // 0x94, set to keep the stick off the camera
    uint8_t unk98[8];
    Entity* entity;       // 0xA0, the entity
    int32_t previousMode; // 0xA4, the mode before mode
    int32_t mode;         // 0xA8, the mode
    int32_t queuedMode;   // 0xAC, the mode Garage_SetMode was asked to queue
    Camera camera;        // 0xB0, "garage_player_%d"
    uint8_t unk17C[4];
    WorldPad* pad;         // 0x180, the player's pad
    VehicleEditor* editor; // 0x184, the vehicle editor
    int32_t isEntering;             // 0x188, set by Garage_BeginEntering
    int32_t openedWithBlueprint;    // 0x18C, set when a blueprint went on the bench as the garage opened
    int32_t isLeaving;              // 0x190, set once Garage_Exit starts leaving
    int32_t isLeavingForTestDriveOrMultiplayer; // 0x194, likewise for a test drive, or any exit when online
    int32_t isLeavingIntoDlcTestTrack;   // 0x198, likewise in the garage of the DLC test track
    int32_t placesBenchVehicle;     // 0x19C, set for the bench vehicle to be placed in the test track
    int32_t buttonHoldoffFrames;    // 0x1A0, 2 from the exit and workshop modes
    int32_t partsDisplayIsBusy;     // 0x1A4, set by the parts display while its parts move or a button is pressed
    uint32_t exitPage;              // 0x1A8, the exit mode's page, 0 to 4
    uint32_t lastExitPage;          // 0x1AC, exitPage as the exit mode last left it
    int32_t waitsForStickCenter;    // 0x1B0
    float firstCutsceneDelay;       // 0x1B4, a time from 2 to 10 before firstCutscene
    float secondCutsceneDelay;      // 0x1B8, likewise for secondCutscene
    Cutscene* firstCutscene;  // 0x1BC
    Cutscene* secondCutscene; // 0x1C0
    uint8_t unk1C4[0xC];
    Entity* spawnedVehicle;   // 0x1D0, a vehicle Garage_TakeBackVehicle takes back with an effect
    Entity* benchVehicle;     // 0x1D4, the vehicle on the bench
    Array* otherVehicles;     // 0x1D8, more vehicles
    uint32_t packedSize;      // 0x1DC, the garage's
    float clearBenchHoldTime; // 0x1E0, how long the button that clears the bench has been held
    float spawnBlend;         // 0x1E4, how far the held vehicle is drawn to spawnDrawPosition
    uint8_t unk1E8[8];
    Vec4 spawnPosition;           // 0x1F0, where Garage_SpawnPickedBlock spawned the block
    Vec4 spawnDrawPosition;       // 0x200
    int32_t blockGroupsAreStale;  // 0x210, set when the bench mode left
    int32_t blockGroupCount;      // 0x214, how many block groups the bench vehicle has
    int32_t flashingGroup;        // 0x218, the one whose blocks flash
    float nextFlashTime;          // 0x21C, the time until the next one does
    int32_t blockGroupsAreJoined; // 0x220, set while they are all joined
    AssetId spawnBlock;           // 0x224, the block Garage_SpawnPickedBlock spawns
    int32_t awaitsSpawnedVehicle; // 0x228
    int32_t isPlacingDone;               // 0x22C
    uint32_t pickedColor;         // 0x230, the colour GaragePaintsDisplay picked
    uint8_t unk234[8];
    AssetId blueprintId;          // 0x23C, the blueprint id the last load or save used
    AssetId leaveSaveBlueprintId; // 0x240, the blueprint id a save on leaving goes to
    int32_t isSaving;             // 0x244, with mode 7, keeps the garage from closing
    int32_t hasUnsavedChanges;    // 0x248, cleared by a load or save, set by getting a blueprint or deleting this one
    char16_t typedName[0x40]; // 0x24C, the name typed for it
    uint32_t tutorialFlag;        // 0x2CC, the tutorial's flag
    void* tutorialAsset;          // 0x2D0, the tutorial's asset, set while it runs
    int32_t* tutorialStep;        // 0x2D4, the editor checks for 4 in it
    int32_t tutorialStepStarts;   // 0x2D8, set to 1 when a tutorial starts
    float tutorialStepTime;       // 0x2DC, the time a tutorial's dialog step has left
    uint32_t tutorialCursor;      // 0x2E0, a packed cursor the editor takes while hasTutorialCursor is set
    int32_t hasTutorialCursor;    // 0x2E4
    int32_t tutorialRunsFromMode; // 0x2E8, set while the tutorial runs from the bench and garage modes
    char tutorialClass[0x40];       // 0x2EC, the class the tutorial asks for, or empty
    char tutorialGrouping[0x40];    // 0x32C, and its grouping
    char tutorialSubGrouping[0x40]; // 0x36C, and that one's
    uint32_t tutorialTargetCell;     // 0x3AC, a packed position whose y the editor's cursor can take
    int32_t tutorialTurn;            // 0x3B0, the turn the tutorial wants the block placed with
    int32_t tutorialOtherTurn;       // 0x3B4, another that will do while tutorialAllowsOtherTurn is set
    int32_t tutorialChecksTurn;      // 0x3B8, clear, any turn will do
    int32_t tutorialAllowsOtherTurn; // 0x3BC
    int32_t tutorialBlockWasPlaced;  // 0x3C0, ends the tutorial's placing step
    AssetId tutorialPlaceDialog;     // 0x3C4, the dialog once the held block is where it's wanted
    class SelectEffect* tutorialEffect; // 0x820017F8, 0x3C8, shows where the block goes; it ends when the tutorial does
    int32_t tutorialBlocksInput; // 0x3CC
    int32_t tutorialPage;        // 0x3D0, the exit page the tutorial wants, 5 for none
    int32_t tutorialEditorBits;  // 0x3D4
    uint8_t unk3D8[8];
};

// A tutorial of the garage's tutorials, 144 bytes on the Xbox.
struct GarageTutorialEntry
{
    AssetId asset;       // 0x00, the tutorial's asset
    char flagName[0x8C]; // 0x04, the flag it sets
};

// The cutscenes an exit mode page plays, as the slot's fields of the same names.
struct GaragePageCutscenes
{
    AssetId firstCutscene;  // 0x00
    AssetId secondCutscene; // 0x04
};

// The pit stop garage: what a world's level->challenges points to, 0x9C0 bytes on the Xbox, with one slot per local
// player. Offsets in comments are the Xbox's.
struct PitStopGarage
{
    Vec4 avatarPosition;         // 0x00, where the player's avatar stands
    Vec4 garagePosition;         // 0x10, where the garage is
    Vec4 pageCameraPositions[5]; // 0x20, where the camera goes for the exit mode's pages, in the order 0, 3, 1, 4, 2
    Vec4 pageCameraTargets[5];   // 0x70, and what it looks at
    GameWorld* world;            // 0xC0, the world
    Entity* pitStop;             // 0xC4, the pit stop
    LocTextReader locText;       // 0xC8, "garage"
    InlineArray paintSets;       // 0xEC
    LevelDialogHint* hints; // 0x100, an asset of hints, 0x48 bytes each
    float pulse;                  // 0x104, a pulse of pulseBase's size
    float pulseBase;              // 0x108
    float pulseAmount;            // 0x10C, how much of it the pulse adds
    float pulseTimeLeft;          // 0x110, the time the pulse has left
    float pulseLength;            // 0x114, how long one is
    float nextPulseTime;          // 0x118, the time until the next
    float pulsesPerSecond;        // 0x11C, pulses a second
    int32_t holdsTransition;      // 0x120, set while it holds a transition
    AssetId firstVisitDialog;     // 0x124, the dialog the first visit shows
    AssetId secondVisitDialog;    // 0x128, and the second
    int32_t visitDialogId;        // 0x12C, that dialog while it's up, else -1
    AssetId tutorials;            // 0x130, the tutorials, GarageTutorialEntry each
    AssetId blockSpawnEffect;     // 0x134, the effect a spawned block shows
    AssetId takeBackEffect;       // 0x138, the effect a vehicle taken back shows
    AssetId showsBlockGoal;       // 0x13C, set, a tutorial shows where its block goes
    AssetId blueprintSpawnEffect; // 0x140, the effect a blueprint spawned on the bench shows
    uint8_t unk144[4];
    GaragePageCutscenes pageCutscenes[5]; // 0x148, by exit mode page
    uint32_t openCue;       // 0x170, a cue that plays at cueVolume while it's open
    uint32_t secondOpenCue; // 0x174, and another
    uint32_t nearCameraCue; // 0x178, the cue for the first camera distance
    uint32_t farCameraCue;  // 0x17C, and for the others
    float cueVolume;        // 0x180
    AssetId fallbackBlueprints[2]; // 0x184, per player slot, the blueprint id deleting the slot's leaves it
    uint32_t packedSize; // 0x18C, a packed size from its params
    GaragePlayerSlot slots[2]; // 0x190
    uint32_t enteringPlayerSlot; // 0x950, the player slot Garage_BeginEntering took
    InlineArray removedCameras[2];    // 0x954, per viewport slot, the cameras it took off the other player's viewport
    Profile* removedCameraPlayers[2]; // 0x97C, and the player they are for
    InlineArray hiddenEntities; // 0x984, the entities it hid
    int32_t floorWasLookedFor;   // 0x998, set once floorHeight was looked for
    float floorHeight;           // 0x99C, the floor's height
    int32_t leavesVehicleBehind; // 0x9A0, set, it leaves the vehicle behind
    uint32_t sponsorScene;       // 0x9A4, the scene that waits for a guest's sponsor, or -1
    PitStopGarage** saveBackPointer; // 0x9A8, a save's way back to it, cleared when it goes
    int32_t leaveSaveIsDone; // 0x9AC, set when the save on leaving is done
    int32_t leaveSaveWorked; // 0x9B0, and whether it worked
    int32_t blocksClosing;   // 0x9B4, keeps the garage from closing while set
    uint32_t openScene;      // 0x9B8, a scene id, closed when it goes
    Profile* savingPlayer;   // 0x9BC, the player who saves
};

uint32_t Player_SlotFromController(Profile* profile);           // 0x8221A350
bool Garage_IncludesPlayer(PitStopGarage* garage, Profile* profile); // 0x824ED228
// Starts taking the player into the garage from the entity's place: it holds every world group and may begin a
// transition.
bool Garage_BeginEntering(PitStopGarage* garage, Entity* entity, Profile* player, int32_t transition); // 0x824ED278
void Garage_Destroy(PitStopGarage* garage); // 0x824EC148
// Shows the hint of the garage's hints for the player unless their tutorial is running.
bool Garage_ShowHint(PitStopGarage* garage, Profile* player, int32_t hint); // 0x824F0208
// The blocks of the vehicles in the player's slot's otherVehicles added up.
int32_t Garage_CountOtherVehicleBlocks(PitStopGarage* garage, Profile* player); // 0x824EB010
// Leaves the player's mode for the new one; with queue it only notes it in queuedMode.
void Garage_SetMode(PitStopGarage* garage, Profile* player, int32_t mode, int32_t queue); // 0x824EC398
// Ends the player's tutorial, then leaves the garage when exit is set and the tutorial didn't run from a mode.
void Garage_EndTutorial(PitStopGarage* garage, Profile* player, int32_t exit); // 0x824F0AD0
bool Garage_Exit(PitStopGarage* garage, Profile* player);                      // 0x824EF2D8
bool Garage_LeaveIntoDlcTestTrack(PitStopGarage* garage, Profile* player); // 0x824EE588, onto the DLC test track around it
bool Garage_LeaveForTestDriveOrMultiplayer(PitStopGarage* garage, Profile* player); // 0x824EE648, the car park when online
void Garage_EndFirstPageCutscene(PitStopGarage* garage, Profile* player); // 0x824EAAF0, restarts firstCutsceneDelay
void Garage_EndSecondPageCutscene(PitStopGarage* garage, Profile* player); // 0x824EABA0, restarts secondCutsceneDelay
// Takes back the slot's spawnedVehicle (which 0) or benchVehicle (which 1), giving its blocks back to the player.
void Garage_TakeBackVehicle(PitStopGarage* garage, Profile* player, int32_t which); // 0x824EAE58
// Takes back each vehicle of the slot's otherVehicles, giving their blocks back to the player.
void Garage_TakeBackOtherVehicles(PitStopGarage* garage, Profile* player); // 0x824EAF38
// Puts a new empty vehicle on the bench.
void Garage_PutEmptyVehicleOnBench(PitStopGarage* garage, Profile* player); // 0x824EB088
// Spawns the blueprint id on the bench, a slot id from the player's storage; blocks they lack stay models.
void Garage_LoadBlueprintOntoBench(PitStopGarage* garage, Profile* player, const AssetId* id); // 0x824EB100
// Likewise for blueprint data already loaded, such as a received one.
void Garage_PutReceivedBlueprintOnBench(PitStopGarage* garage, Profile* player,
                                                              const VehicleBlueprint* blueprint); // 0x824EB2B8
// Saves the bench vehicle as the blueprint id under the name; false when the save couldn't start.
bool Garage_SaveBenchVehicle(PitStopGarage* garage, Profile* player, const AssetId* id, const char16_t* name,
                            void (*callback)(IoResult*, void*), void* userData); // 0x824EB430
// The blueprints display's delete: Storage_RemoveAssetSync on the blueprint id, which resets the slot's blueprintId when it's
// that.
void Garage_DeleteBlueprint(PitStopGarage* garage, Profile* player, const AssetId* id); // 0x824EB4E0
void Garage_MarkBenchVehicleUnsaved(PitStopGarage* garage, Profile* player, int32_t reset); // 0x824EB5B0
// Starts tutorial index of the garage's tutorials from a mode when fromMode is set; true when it has an asset.
bool Garage_StartTutorial(PitStopGarage* garage, Profile* player, uint32_t index,
                                             int32_t fromMode); // 0x824F0888
void Player_TakeBackVehicleBlocks(Profile* player, Entity* vehicle, int32_t remove);        // 0x824FAE98
// Moves the garage camera by the right stick when input is set; snap puts it there at once.
void Garage_UpdateCamera(PitStopGarage* garage, Profile* player, int32_t input, int32_t snap); // 0x824EB910
void Garage_EnterPaintsMode(PitStopGarage* garage, Profile* player, int32_t previous); // 0x824F0340
void Garage_EnterPaintBlocksMode(PitStopGarage* garage, Profile* player, int32_t previous);          // 0x824F0268
void Garage_EnterWorkshopMode(PitStopGarage* garage, Profile* player, int32_t previous); // 0x824F0440
void Garage_LeavePlaceBlockMode(PitStopGarage* garage, Profile* player, int32_t mode);     // 0x824F0760
void Garage_EnterPlaceBlockMode(PitStopGarage* garage, Profile* player, int32_t previous); // 0x824F0650
void Garage_EnterMenuMode(PitStopGarage* garage, Profile* player, int32_t previous);       // 0x824EA248
void Garage_EnterModifyMode(PitStopGarage* garage, Profile* player, int32_t previous);      // 0x824F18E8
void Garage_SetWorkshopFaceButtons(PitStopGarage* garage, Profile* player, int32_t single);    // 0x824F0538
void Garage_SetMenuFaceButtons(Profile* player, int32_t skip);                  // 0x824E9C20
// Shows the exit mode's page and moves the camera to it; snap puts it there at once.
void Garage_ShowMenuPage(PitStopGarage* garage, Profile* player, uint32_t page, int32_t snap); // 0x824EA778
void Garage_GetMenuPageCamera(PitStopGarage* garage, Profile* player, Vec4* target, Vec4* position); // 0x824EAA50
// Spawns the slot's spawnBlock as a vehicle by the cursor or bench, or gives null when the player has none.
Entity* Garage_SpawnPickedBlock(PitStopGarage* garage, Profile* player); // 0x824EB610
