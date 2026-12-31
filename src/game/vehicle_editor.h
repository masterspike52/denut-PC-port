#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"

struct Array;
struct PitStopGarage;
struct D3DPixelShader;
struct D3DSurface;
struct D3DVertexDeclaration;
struct D3DVertexShader;
struct Entity;
struct ModelInstance;
struct Profile;
struct VehicleBlock;
struct GameWorld;

// One of the editor's 44 sounds, filled from its cue asset.
struct VehicleEditorCue
{
    uint32_t cue;         // 0x00, the cue
    int32_t isPositional; // 0x04, set when it plays at a position in the world
};

// A nearbyVehicles entry, 12 bytes on the Xbox.
struct VehicleEditorNearbyVehicle
{
    Entity* vehicle;       // 0x00, a vehicle near enough to pick up
    float angle;           // 0x04, its angle about the edited one, within a turn
    float distanceSquared; // 0x08, its squared distance to the cursor; they are sorted by it
};

// A mirrorPlaces entry: a place to try the held vehicle, best first once sorted by score.
struct VehicleEditorMirrorPlace
{
    uint32_t cell; // 0x00, the packed position
    int32_t turn;  // 0x04, its kBlockTurns turn
    float score;   // 0x08, its score
};

// What the editor is made from, 48 bytes; the second offsets are where the editor keeps them.
struct VehicleEditorParams
{
    AssetId cursorModel;       // 0x00, its model
    AssetId cueTable;          // 0x04, its sound cues
    uint32_t markerTexture;    // 0x08, 0x214
    uint32_t startEffect;      // 0x0C, 0x210
    float reach;               // 0x10, 0x21C, when it's made with -1
    float turnRepeatDelay;     // 0x14, 0x2B8
    AssetId vertexShader;      // 0x18, a vertex shader
    AssetId firstPixelShader;  // 0x1C, two pixel shaders
    AssetId secondPixelShader; // 0x20
    float minDamageDelay;      // 0x24, 0x2EC
    float maxDamageDelay;      // 0x28, 0x2F0
    float damage;              // 0x2C, 0x2F4
};
static_assert(sizeof(VehicleEditorParams) == 0x30);

// One of the pad's sticks as the editor follows it, 16 bytes.
struct VehicleEditorStick
{
    float repeatDelay; // 0x00, the time until it moves the cursor again
    float heldTime;    // 0x04, how long it has been held over
    float lastX;       // 0x08, where it was the last step
    float lastY;       // 0x0C
};

// The vehicle editor, 0x330 bytes on the Xbox; offsets in comments are the Xbox's.
struct VehicleEditor
{
    Vec4 heldRotation;          // 0x00, the held vehicle's turn
    uint32_t heldOffset;        // 0x10, a packed offset the held vehicle's centre goes to
    GameWorld* world;           // 0x14, the world
    Entity* avatar;             // 0x18, the player's avatar, whose outline shows the blocks without a garage
    PitStopGarage* garage;         // 0x1C, the garage, if any
    ModelInstance* cursorModel; // 0x20
    VehicleEditorCue cues[44];  // 0x24
    int32_t mode;               // 0x184, the mode
    int32_t previousMode;       // 0x188, the mode before it
    int32_t skipsStep;          // 0x18C
    Profile* player;            // 0x190, the player
    float unk194;               // 0x194
    float unk198;               // 0x198
    float unk19C;               // 0x19C
    float unk1A0;               // 0x1A0
    uint8_t unk1A4[4];
    uint32_t cursor;           // 0x1A8, the packed cursor
    uint32_t previousCursor;   // 0x1AC, where it was when mode 5 began
    Entity* startHeld;         // 0x1B0
    Entity* vehicle;           // 0x1B4, the vehicle being edited
    InlineArray outlineBlocks; // 0x1B8, 20-byte entries
    uint8_t unk1CC;            // 0x1CC
    uint8_t unk1CD[0x20C - 0x1CD];
    int32_t unk20C;                          // 0x20C
    AssetId startEffect;                     // 0x210, the effect mode 3 starts with
    AssetId markerTexture;                   // 0x214, marker's texture
    class RegionWalls* marker;               // 0x82001814, 0x218, the marker around the vehicle
    float reach;                             // 0x21C, how far it reaches for vehicles, and the marker's radius
    int32_t markerFadesIn;                   // 0x220, set while the marker comes in
    int32_t markerFadesOut;                  // 0x224, and while it goes out
    float markerFadeTime;                    // 0x228, how far in it is, up to half a second
    D3DVertexDeclaration* vertexDeclaration; // 0x22C
    D3DVertexShader* vertexShader;           // 0x230
    D3DPixelShader* secondPixelShader;       // 0x234
    D3DPixelShader* firstPixelShader;        // 0x238
    D3DSurface* surface;                     // 0x23C
    uint32_t startTime;                      // 0x240, the tick count when it took the vehicle
    int32_t isInGarage;                      // 0x244, set with a garage
    int32_t keepsDropped;                    // 0x248, the garage slot's mode is 9
    int32_t placesBlocks;                    // 0x24C, it's 6
    int32_t paintIsPicked;                   // 0x250, it's 4
    int32_t isInTutorial;                    // 0x254, the garage slot's tutorial runs
    int32_t tutorialPlacesBlock;             // 0x258, the garage slot's tutorialStep holds 4
    int32_t locksLeftRightTurn;              // 0x25C, isInTutorial and the slot's tutorialEditorBits bit 1
    int32_t locksUpDownTurn;                 // 0x260, and bit 2
    int32_t locksLayer;                      // 0x264, and bit 4
    Entity* pickedVehicle;                   // 0x268, the nearbyVehicles entry picked in mode 4
    int32_t pickedIndex;                     // 0x26C, its index
    Entity* previousPicked;                  // 0x270, the entry mode 4 picks first
    InlineArray nearbyVehicles;              // 0x274, VehicleEditorNearbyVehicle
    int32_t needsJoinCheck;                  // 0x288
    Entity* held;                            // 0x28C, the vehicle held
    int32_t turn;                            // 0x290, its kBlockTurns turn
    int32_t placedTurn;                      // 0x294, the turn it was placed with
    uint8_t unk298[4];
    uint32_t heldCentre;       // 0x29C, the held vehicle's packed centre
    uint32_t heldOrigin;       // 0x2A0, where its origin cell goes
    int32_t canPlace;          // 0x2A4
    int32_t cellsAreFree;      // 0x2A8, whether its cells land free there
    int32_t joinsVehicle;      // 0x2AC
    int32_t hasAnotherBlock;   // 0x2B0, whether the player has another of the block just placed
    int32_t resetsTurn;        // 0x2B4, set when the turn should start from none
    float turnRepeatDelay;     // 0x2B8, the dpad's hold time past which turns don't wait for the last one
    float dpadHeldTime;        // 0x2BC, how long the dpad has been held in mode 1
    Array* blockingBlocks;     // 0x2C0, the vehicle's blocks in the held one's way
    Array* touchedBlocks;      // 0x2C4, and those it would touch
    VehicleBlock* cursorBlock; // 0x2C8, the block under the cursor
    uint8_t unk2CC[4];
    Entity* removedBlocks;    // 0x2D0, blocks taken off, which the next step gives back
    int32_t canUndo;          // 0x2D4, set while what it holds can go back to undoCursor
    uint32_t undoCursor;      // 0x2D8, the packed cursor as it was taken off
    float selectHoldTime;     // 0x2DC
    float deselectHoldTime;   // 0x2E0
    int32_t paintsAll;        // 0x2E4, set while painting the whole vehicle
    float damageDelay;        // 0x2E8, a random time between minDamageDelay and maxDamageDelay
    float minDamageDelay;     // 0x2EC
    float maxDamageDelay;     // 0x2F0
    float damage;             // 0x2F4
    InlineArray mirrorPlaces; // 0x2F8, VehicleEditorMirrorPlace
    uint32_t mirrorCell;      // 0x30C, the packed cell the held vehicle is mirrored about
    VehicleEditorStick sticks[2]; // 0x310, the left and right stick
};

void VehicleEditor_Free(VehicleEditor* editor); // 0x8262D3B8, frees it
// Starts editing the vehicle, holding held at the offset and turn; paint starts in mode 6.
void VehicleEditor_StartEditing(VehicleEditor* editor, Entity* vehicle, Entity* held, Profile* player, int32_t bench,
                          const uint32_t* offset, const Vec4* rotation, int32_t paint); // 0x8262D4D8
void VehicleEditor_StopEditing(VehicleEditor* editor, Profile* player); // 0x8262D5F8, stops editing
void VehicleEditor_GetCursorPosition(VehicleEditor* editor, Vec4* out); // 0x8262D6B0, the cursor in the world
void VehicleEditor_SetMode(VehicleEditor* editor, int32_t mode); // 0x8262D778, changes mode
void VehicleEditor_StartPlacing(VehicleEditor* editor); // 0x82630340, mode 1's start
void VehicleEditor_EndPlacing(VehicleEditor* editor, int32_t mode); // 0x82630558, mode 1's end
void VehicleEditor_StartPicking(VehicleEditor* editor); // 0x8262FBB8, mode 4's start
void VehicleEditor_ClearMarksAndDropHeld(VehicleEditor* editor); // 0x8262E230, mode 5's start
bool VehicleEditor_CanExit(VehicleEditor* editor); // 0x8262F488, whether mode 3 offers "exiteditor"
void VehicleEditor_PlayCue(VehicleEditor* editor, int32_t cue, const Vec4* position); // 0x82633D78
void VehicleEditor_UpdateSelectLabels(VehicleEditor* editor, bool exit); // 0x8262EC50, mode 3's labels
void VehicleEditor_UpdatePaintLabels(VehicleEditor* editor);             // 0x8262FA50, mode 6's labels
void VehicleEditor_UpdatePickLabels(VehicleEditor* editor); // 0x8262FF20, mode 4's labels
void VehicleEditor_UpdateStatusDials(VehicleEditor* editor);       // 0x8262DE58, the status dials
void VehicleEditor_LetGoOfVehicle(VehicleEditor* editor); // 0x8262DDA8
void VehicleEditor_SetUpForVehicle(VehicleEditor* editor, Entity* vehicle, int32_t paint); // 0x8262DB28
bool VehicleEditor_ClampCursor(VehicleEditor* editor); // 0x82633230, keeps the cursor in reach
void VehicleEditor_UpdateHeldOrigin(VehicleEditor* editor); // 0x826321C0
void VehicleEditor_SetCursorForHeld(VehicleEditor* editor, Entity* held, const uint32_t* position,
                                           int32_t turn); // 0x826322F8
// Finds a place for the held vehicle, from the previous cursor with fromPrevious; 1 when it fits.
int32_t VehicleEditor_FindPlaceForHeld(VehicleEditor* editor, int32_t fromPrevious); // 0x82631D68
void VehicleEditor_CollectMirrorPlaces(VehicleEditor* editor); // 0x82632870, fills mirrorPlaces
// The turn that mirrors the single block onto the block through kind 2 to 4's axis.
void vehicleBlock_GetMirroredTurn(const VehicleBlock* single, const VehicleBlock* block,
                                           int32_t kind, int32_t* out); // 0x82632C30
void VehicleEditor_UpdateHeldPlacement(VehicleEditor* editor); // 0x82632EF8, places the held vehicle
bool VehicleEditor_IsCellOnCursorLayer(VehicleEditor* editor, const uint32_t* cell); // 0x82632FE8
int32_t VehicleEditor_VisitCellOffLayer(const uint32_t* cell, void* context); // 0x8262D008
int32_t VehicleEditor_VisitCellOffCursorRay(const uint32_t* cell, void* context); // 0x8262D040
int VehicleEditorMirrorPlace_CompareScores(const void* a, const void* b); // 0x826340D8, lowest first
void VehicleEditor_UpdateBlockFading(VehicleEditor* editor, int32_t mode, int32_t hint); // 0x8262CDA0
bool VehicleEditor_IsBlockInFrontOfCursor(VehicleEditor* editor, const VehicleBlock* block); // 0x8262CF40
void VehicleEditor_ReadGarageState(VehicleEditor* editor); // 0x821B6F40, reads the garage slot's state
