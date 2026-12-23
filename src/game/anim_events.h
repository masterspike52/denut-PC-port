#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "game/cutscene.h"
#include "game/localization.h"

// The data of a camera or message anim event; offsets are the Xbox's.
struct AnimEventData
{
    uint32_t unk00;
    float startTime; // 0x04, the seek time when seekTime isn't positive
    float endTime;   // 0x08, where to seek once the dialog is done
    uint32_t unk0C;
    uint32_t dialogOrMessage; // 0x10, the dialog of a camera event, the message of a message event
    float seekTime;           // 0x14
    int32_t holdsCutscene; // 0x18, hold the cutscene while the dialog plays
    int32_t endsCutscene;  // 0x1C
};

// One of a dialog actor's talk anims, 12 bytes.
struct Dialog_100_00_04
{
    uint32_t animSet;  // 0x00
    AssetId talkAnim;  // 0x04, played while it talks
    AssetId afterAnim; // 0x08, played once it stops
};

// What a dialog actor slot's loadedActor points to: a shared asset reference; offsets in comments are the Xbox's.
struct Dialog_100_00
{
    void* asset; // 0x00, the asset, a DialogActorAsset
    const Dialog_100_00_04* talkAnims[4]; // 0x04, its talk anims, per set
    int32_t talkAnimCounts[4];            // 0x14, how many of each
    const AssetId* voiceCues[4];          // 0x24, per set, the voice cues for short, medium and long pages
    int32_t referenceCount; // 0x34, references; the last one releases asset and frees the block
};

// The asset a dialog actor slot shares.
struct DialogActorAsset
{
    uint32_t usesTopRightBox;  // 0x00, its lines': set for the top right speech box
    float cameraOffset[3];     // 0x04, where the camera sits from the actor, turned by its facing
    float lookAtPoint[3];      // 0x10, the point the camera looks at, in the actor's frame
    float parentedHeightScale; // 0x1C, scales their y while the actor has a parent
    AssetId standInObject;     // 0x20, the object a dialog spawns for the actor when the world has none
    AssetId listenAnim;         // 0x24, what the other actor plays when it starts talking
    AssetId startAnim;          // 0x28, what it plays when it starts talking, by talk anim set: the rest
    AssetId startAnimSet2;      // 0x2C, set 2
    AssetId startAnimSets1And3; // 0x30, sets 1 and 3
    AssetId unk34;              // 0x34, another animation
    AssetId delayedAnim;        // 0x38, what it plays a while after it starts talking
    uint32_t modelSwitchBits; // 0x3C, bits of its model's 0x8C values to set to 1
    int32_t boxLocatorNumber; // 0x40, the number of its side-on camera locator, 0 for the plain one
    int32_t boxCanMove;       // 0x44, its box's DialogBoxMotion::canMove
    float boxLocatorDistance; // 0x48, how far along the locator's axis the box goes
    float boxPosition[3];        // 0x4C, the box's place without the locator
    float faceCameraPosition[3]; // 0x58, where {FACECAMERA} sends the box
    float nearPlane;             // 0x64, the near plane of its box's view
    float farPlane;              // 0x68, the far plane
    float horizontalFov;         // 0x6C, the horizontal field of view
    float verticalFov;           // 0x70, the vertical one
    float modelHeightOffset;     // 0x74, its model's height offset in the view
    float unk78[6];
    AssetId voiceCuesSet0[3]; // 0x90, voice cues for short, medium and long pages: talk anim set 0
    AssetId voiceCuesSet2[3]; // 0x9C, set 2
    AssetId voiceCuesSet1[3]; // 0xA8, set 1
    AssetId voiceCuesSet3[3]; // 0xB4, set 3
    Dialog_100_00_04 talkAnims[1]; // 0xC0, its talk anims, to the asset's end; each one's animSet is its set
};

// One of a dialog's 33 actor slots, 16 bytes on the Xbox.
struct Dialog_100
{
    Dialog_100_00* loadedActor; // 0x00
    Entity* actor;              // 0x04, the actor
    int32_t playsAnims;         // 0x08, set while it plays the actor's anims
    Entity* standIn;            // 0x0C, an entity taken out with it
};

// The speech box a dialog shows at 0x3E0, 8 bytes on the Xbox.
struct DialogSpeechBox // 0x82554AA0
{
    uint32_t sceneId;    // 0x00, its scene id, -1 without one
    uint8_t isShown;     // 0x04, set while it's shown
    uint8_t hasOwnScene; // 0x05, set when sceneId is its own scene rather than the player's dialog scene
    uint8_t unk06[2];
};

// How a speech box eases towards its place, 0x50 bytes on the Xbox.
struct DialogBoxMotion
{
    Vec4 position;           // 0x00, where it is
    Vec4 homePosition;       // 0x10, where the speaker's side-on camera locator puts it
    Vec4 faceCameraPosition; // 0x20, where {FACECAMERA} sends it
    Vec4 targetPosition; // 0x30, where it's going: homePosition or faceCameraPosition
    int32_t facesCamera; // 0x40, set by {FACECAMERA}, cleared by {FACETEXT}
    int32_t canMove;     // 0x44, it only moves while set
    uint8_t unk48[8];
};

// A record of a dialog asset. Records follow each other by size bytes up to one whose kind is 0.
struct DialogRecord
{
    uint32_t kind; // 0x00, its kind: 1 the header, the others its line's kind
    uint32_t size; // 0x04, its size
};

// The header record, kind 1; Dialog_Init copies its values into the dialog.
struct DialogHeaderRecord : DialogRecord
{
    AssetId locText;         // 0x08, the loctext asset of its lines
    uint32_t holdsWorld;     // 0x0C
    uint32_t slowsWorld;     // 0x10
    uint32_t usesCamera;     // 0x14
    uint32_t takesInput;     // 0x18
    uint32_t holdsOpen;      // 0x1C, set on both, a dialog queued after one can replace its remaining lines
    uint32_t priority;       // 0x20, its priority; lower comes first
    uint32_t replacesQueued; // 0x24, without holdsOpen, queueing it drops the dialogs of no lower priority
    uint32_t playsTalkAnims; // 0x28
    int32_t followUpDelay;   // 0x2C
    uint32_t followUpDialog; // 0x30
    int32_t isInterruptible; // 0x34, a dialog of no lower priority queued after it cuts it off
};

// A kind 2 record: a spoken line.
struct DialogSpeechRecord : DialogRecord
{
    uint32_t speakerSlot;   // 0x08, the speaker's actor slot
    uint32_t listenerSlot;  // 0x0C, the slot of the one spoken to
    uint32_t unk10;         // 0x10, the line's unk105C
    uint32_t choiceButtons; // 0x14
    char textKey[0x40];     // 0x18, its text's key, which the dialog's textKeySuffix is tried on first
    uint32_t messageId;     // 0x58, its startMessage and endMessage
    uint32_t cameraFraming; // 0x5C
    float cameraDistance;   // 0x60
    int32_t cameraAngle;    // 0x64
};

// A kind 3 or 5 record: a value.
struct DialogValueRecord : DialogRecord
{
    uint32_t kindValue; // 0x08, kind 3's cutscene, kind 5's kindValue
};

// A kind 7 record: two actors to prepare for dialog with each other.
struct DialogPairRecord : DialogRecord
{
    char firstName[0x40];    // 0x08, a dbCharData_Id name
    int32_t firstElementId;  // 0x48
    char secondName[0x40];   // 0x4C, the other's
    int32_t secondElementId; // 0x8C
    int32_t actorsMeet;      // 0x90
};

// A kind 8 record: an object type whose 0x89C entries it shows or hides.
struct DialogObjectRecord : DialogRecord
{
    char typeName[0x40];  // 0x08, the type's name
    int32_t showsObjects; // 0x48
};

// An entry of a world's dialog queue, 0x420 bytes on the Xbox; offsets in comments are the Xbox's.
struct Array;
using DialogCallback = void (*)(void* dialog);
struct Dialog
{
    Array* lines;      // 0x00, its lines, DialogLine each
    int32_t lineIndex; // 0x04, the line playing; World_util_8225F138 waits until it's -3
    int32_t id;        // 0x08, its id
    uint32_t assetId;  // 0x0C, its asset id
    WorldPad* pad; // 0x10, the pad it reads
    DialogManager* queue; // 0x14, its queue
    GameWorld* world; // 0x18, the world it plays in
    float waitTime;   // 0x1C
    char textKeySuffix[0x40]; // 0x20
    SceneListObject* notifiedObject; // 0x60, an object told when it ends
    uint32_t playerSlot; // 0x64, its player slot
    int32_t mayStart;         // 0x68, set once it may start; Dialog_Update starts it from the front of the queue
    int32_t popsWhenClosed;   // 0x6C, the queue pops it once it's closed while this is set
    uint32_t holdsWorld;      // 0x70, from its asset: it holds the world's 0x60 counters while it plays
    uint32_t slowsWorld;      // 0x74, from its asset: it slows the world while it plays
    int32_t usesCamera;       // 0x78, set when it uses the queue's camera
    uint32_t takesInput;      // 0x7C, set when it takes a pad and the skip button
    int32_t playsTalkAnims;   // 0x80, set when its actors play talk anims
    int32_t isHoldingWorld;   // 0x84, set while it holds the world's 0x60 counters
    int32_t changedTimeScale; // 0x88, set while it changed the world's time scale
    uint32_t holdsOpen;       // 0x8C
    int32_t closedReturnUi;   // 0x90, set while the player's return UI is closed for it
    uint8_t isInterruptible;  // 0x94
    uint8_t unk95[3];
    uint32_t boxSceneParams[2]; // 0x98, what its speech box scenes are opened with
    float savedTimeScale;    // 0xA0, the world's time scale to put back
    uint32_t replacesQueued; // 0xA4
    uint32_t priority;       // 0xA8, its priority
    int32_t followUpDelay;   // 0xAC, picks the queue timer's time from flt_82102F8C; 0 leaves the timer off
    uint32_t followUpDialog; // 0xB0, the dialog the timer queues
    void* lineSound; // 0xB4, the playing line's sound
    int32_t unkB8;
    int32_t boxIsShown; // 0xBC, set while speechBox is shown
    uint32_t unkC0;
    int32_t hasStarted; // 0xC4, set once it has started
    uint32_t skipDelayFrames; // 0xC8, frames left before the skip button counts
    uint32_t chosenButton;    // 0xCC, the flags World_util_8225F138 hands to the level's dialogAnswer once it's stopped
    Cutscene* cutscene; // 0xD0, the cutscene it plays
    uint32_t endsCutscene;  // 0xD4, set to end the cutscene once it's done
    int32_t holdsCutCamera; // 0xD8, set while it holds the front of the world's cut camera queue
    LocTextReader locText; // 0xDC, its text
    Dialog_100 actors[33];          // 0x100, its actors
    DialogCallback releaseCallback; // 0x310, called first when it's released
    uint8_t unk314[8];
    int32_t talkAnimsStarted; // 0x31C, set once the playing line's talk anims started
    int32_t talkAnimState;    // 0x320, 1 while talkingActor plays its after-talk anim, 2 while it may pick a talk anim
    uint8_t unk324[4];
    Entity* talkingActor;              // 0x328, the actor playing a talk anim
    int32_t talkAnimSlot;              // 0x32C, its anim slot
    const AssetId* afterAnim;          // 0x330, what it plays once it stops
    int32_t talkAnimSet;               // 0x334, the talk anim set
    int32_t delayedAnimPending;        // 0x338, set while delayedAnimTimer counts down
    float delayedAnimTimer;            // 0x33C
    DialogBoxMotion topRightBoxMotion; // 0x340, the top right speech box's
    DialogBoxMotion otherBoxMotion;    // 0x390, the other's
    DialogSpeechBox speechBox; // 0x3E0
    uint8_t opensOwnBox; // 0x3E8, opens its own speech box scene rather than the player's dialog scenes
    uint8_t unk3E9[3];
    char16_t* textValues;  // 0x3EC, a copy of a string it was queued with
    InlineArray hiddenEntities;     // 0x3F0, entities it raised the hiddenCount of
    InlineArray hiddenBodyEntities; // 0x404, entities whose unkE4 flag 0x08000000 it clears
    uint8_t unk418[8];
};

// A line of a dialog, 0x10AC bytes on the Xbox; only what the decompiled code touches, at the Xbox's offsets.
struct DialogLine
{
    int32_t kind;            // 0x00, its kind; 2 waits on messages
    int32_t wasStarted;      // 0x04, Dialog_EndCutscene sets it on the playing line
    int32_t state;           // 0x08, its state; 6 moves the dialog on to the next line
    float delay;             // 0x0C, counts down by the dialog's step
    int32_t stateChanged;    // 0x10, set for the step after state changes
    int32_t startsTalkAnims; // 0x14, set to start its talk anims
    Entity* speaker;       // 0x18, the speaker
    Entity* listener;      // 0x1C, the one spoken to
    uint32_t speakerSlot;  // 0x20, the speaker's actor slot; WorldHook4_helper_823EC378 matches lines by it
    uint32_t listenerSlot; // 0x24, the actor slot of the one spoken to
    uint8_t unk28[8];
    uint32_t usesTopRightBox; // 0x30, set for the top right speech box
    int32_t typedLength;      // 0x34, how far its text is typed, -1 before it starts
    float charDelay;          // 0x38, the delay before the next character
    char16_t text[0x800]; // 0x3C, its text, with [..], <..>, {..} and &..; markup
    int32_t lastPage;       // 0x103C, its last page
    int32_t page;           // 0x1040, the page showing
    int32_t pageStart;      // 0x1044, where that page starts in text
    int32_t atPageBreak;    // 0x1048, set once typing reaches a {PAGEBREAK}
    float pageHoldTime;     // 0x104C, how long the page stays before the next one
    uint32_t cameraFraming; // 0x1050, how WorldHook7_helper_823ED3C8 frames it: 0 to 5
    float cameraDistance;   // 0x1054, the distance framings 2 to 5 add
    int32_t cameraAngle;    // 0x1058, framings 4 and 5: degrees the camera turns about the pair
    uint32_t unk105C;       // 0x105C
    uint8_t unk1060[8];
    uint32_t choiceButtons;    // 0x1068, the choice buttons it offers, bits 0-3 for 0x1000-0x8000; keeps skipping off
    int32_t pageCharsTyped;    // 0x106C, the page's characters typed
    uint32_t startMessage;     // 0x1070, a message it waits on
    uint32_t endMessage;       // 0x1074, another
    int32_t endMessageArrived; // 0x1078, set when the playing line's endMessage arrives
    int32_t pageOverflows;     // 0x107C, what DialogDisplay_ShowSpeechText returned for the page; it stays 5 s longer
    int32_t objectType;        // 0x1080, kind 8: the id of the world's 0x89C entries it shows or hides
    int32_t showsObjects;      // 0x1084, kind 8: shows them while set
    AssetId cutsceneId;        // 0x1088, kind 3: the cutscene it starts
    uint8_t unk108C[4];
    uint32_t kindValue;      // 0x1090, kind 5's record value
    Entity* firstActor;      // 0x1094, kind 7: an actor told to prepare for dialog with secondActor
    Entity* secondActor;     // 0x1098, kind 7: the other one
    int32_t firstElementId;  // 0x109C, what firstActor's message carries
    int32_t secondElementId; // 0x10A0, what secondActor's message carries
    int32_t actorsMeet;      // 0x10A4, both messages carry it; while set the line waits on the two actors
    float settleTime;        // 0x10A8, how long it has waited since they were ready
};

void WorldHook4_util_823EB620(Dialog* dialog, uint32_t message, bool atStart); // 0x823EB620

void AnimEvent_OnCameraEvent(Cutscene* cutscene, CutsceneEventState* state, CutsceneEvent* event, Entity* actor,
                             int32_t phase); // 0x823E9070
void AnimEvent_OnMessageEvent(Cutscene* cutscene, CutsceneEventState* state, CutsceneEvent* event, Entity* actor,
                              int32_t phase); // 0x823E91C8
void AnimEvent_OnCameraEvent_callback_823E92C8(Cutscene* cutscene);                            // 0x823E92C8
void AnimEvent_OnCameraEvent_callback(void* dialog);                                           // 0x823E9278
