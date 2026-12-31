#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/memory.h"

using AssetId = uint32_t;

struct ViewportLayoutStack;
struct Profile;
struct ViewportLayoutEntry;
struct Array;
struct D3DTexture;
struct GameWorld;

// An entry of the app's scene table; 12 bytes on the Xbox.
struct SceneTableEntry
{
    uint32_t id;
    void* object;      // 0x04, the XUI object
    int32_t isRemoved; // 0x08
};

// A node of a bucket's list of the instance numbers its dropped entries had; Mem_Alloc'd, 8 bytes on the Xbox.
struct SceneTableFreeNumber
{
    SceneTableFreeNumber* next;
    uint32_t number; // the low 16 bits of the entry's id
};

// One bucket of the scene table. Entries removed during a walk are only dropped when the last walk ends.
struct SceneTableBucket
{
    Array* entries;  // 0x00, SceneTableEntry elements
    Array* removed;  // 0x04, pointers to entries removed during a walk
    int32_t walking; // 0x08, nested walks in progress
    int32_t sorted;  // 0x0C, entries are kept sorted by id
    SceneTableFreeNumber* firstFreeNumber; // 0x10, the first of the dropped entries' numbers
    SceneTableFreeNumber* lastFreeNumber;  // 0x14, the last
};

constexpr int kSceneTableBuckets = 107;

// The app's open scenes, bucketed by the top 16 bits of their ids.
struct SceneTable
{
    SceneTableBucket** buckets;
};

// A message box on the scene stacks: the players it blocks and its scene.
struct SceneStacksModal
{
    int32_t mask; // one bit per player slot, or -1 for all
    uint32_t sceneId;
};

constexpr int kSceneStackCount = 3;
constexpr int kSceneStacksModalCount = 4;

// What App::sceneStacks points to; offsets in comments are the Xbox's.
struct SceneStacks
{
    Array* stacks[kSceneStackCount]; // 0x00, one per player slot, then a shared one at index 2
    SceneTable* sceneTable;          // 0x0C, the app's scene table
    int32_t blocksWorldInput;        // 0x10, set while blockingSceneCount is nonzero; g_worldInputBlockCount counts it
    int32_t blockingSceneCount;      // 0x14, pushed scenes whose XuiSceneDesc::blocksWorldInput is set
    void (*onFocusTaken)(int32_t previous, uint32_t sceneId, void* data); // 0x18, a stack's top scene took focus
    void* focusContext;                              // 0x1C, its data
    int32_t lastTopScenes[kSceneStackCount];         // 0x20, each stack's top scene when last updated, -1 if empty
    int32_t slotStacks[4];                           // 0x2C, each player slot's stack index
    SceneStacksModal modals[kSceneStacksModalCount]; // 0x3C, MessageBox_Register adds them
    uint32_t modalCount;                             // 0x5C
    int32_t broadcastIndices[kSceneStackCount]; // 0x60, per stack; Push and Remove keep it in step with the entries
};

// What App_OpenScene hands App_LoadScene; 32 bytes on the Xbox.
struct SceneOpenParams
{
    struct App* app;            // 0x00, the app; App_LoadScene sets it
    int32_t childSceneId;       // 0x04, -1
    uint8_t slot;               // 0x08, the player slot, 255 for the shared stack
    int32_t hasOwnRenderPass;   // 0x0C, 0
    uint32_t drawsOncePerFrame; // 0x10, App_OpenScene's 8th argument
    uint32_t atBottom;          // 0x14, its 9th
    uintptr_t ownerWorld;       // 0x18, its 5th; the message boxes pass a world through it
    const void* initData;       // 0x1C, its 3rd
};

namespace platform
{
struct Keystroke;
}

// The XDK's XUI module class (vtable 0x82121188); XUI library code, which the port provides natively.
// Its constructor is inlined into App's.
struct CXuiModule
{
    CXuiModule();
    virtual ~CXuiModule();                             // 0x823B6A78
    virtual int32_t Uninit();                          // 0x823B6BA8
    virtual int32_t RunFrame(float milliseconds);      // 0x823B6CD0, input then XUI's timelines
    virtual int32_t RunFrameForElapsedTime();               // 0x823B6C40, RunFrame with the time since the last call
    virtual int32_t ProcessInput();                    // 0x823B6D10
    virtual int32_t Render();                          // 0x823B6DB8
    virtual int32_t RenderWithoutPresent();            // 0x823B6D50
    virtual int32_t RegisterXuiClasses() = 0;
    virtual int32_t UnregisterXuiClasses() = 0;
    virtual int32_t CreateMainCanvas();                // 0x823B6E30

    uint8_t unk04[4];
    void* canvas;              // 0x08, the canvas: the XUI parent App_OpenScene navigates from
    void* deviceContext;       // 0x0C, the XUI device context App_DrawScenes renders through
    int32_t isInitialised;     // 0x10, set once XUI is initialised
    int32_t ownsDeviceContext; // 0x14, 1: the module owns the device context and XUI's renderer
    int32_t unk18;             // 0x18
    uint8_t unk1C[4];
    int64_t counterFrequency; // 0x20, the performance counter's frequency
    int64_t lastFrameCounter; // 0x28, the counter at the last frame; App_OpenScene resets it
};

// The app object that owns the UI scenes; vtable 0x8212114C.
struct App : CXuiModule
{
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    App();           // 0x823B6EE8
    ~App() override; // 0x823B7058, its deleting form 0x8255C0A8
    int32_t RegisterXuiClasses() override;   // 0x823B7550
    int32_t UnregisterXuiClasses() override; // 0x823B75A0, XUI
    virtual int32_t RegisterGameClasses() = 0; // registers the game's scene classes
    virtual int32_t UnregisterGameClasses() = 0; // unregisters them
    virtual int32_t FilterKeystroke(platform::Keystroke* keystroke); // 0x826B9BD0; nonzero lets LoadingScreen_PumpUi pass it on
    virtual void OnStarted(); // 0x824E3AD0, after the app starts
    virtual void OnShutdown(); // 0x824E3AD0

    int32_t hasSkinVisuals;     // 0x30, set once the skin's visuals loaded
    int32_t hasDefaultTypeface; // 0x34, set once the default typeface registered
    int32_t unk38;              // 0x38
    uint8_t unk3C[4];
    int32_t awaitsSkinVisuals;      // 0x40, 1 until the skin's visuals load
    uint8_t unk44[4];
    SceneTable* sceneTable;   // 0x48
    SceneStacks* sceneStacks; // 0x4C
    ViewportLayoutStack* layoutStack;      // 0x50, CameraSystem_Init attaches the audio listener to it
    GameWorld* activeWorld; // 0x54, the active world, which Level_Activate (0x82289908) sets
    int32_t holdsSceneStacks;    // 0x58, App_Update leaves the stacks alone while it's set
    float stackUpdateDelay;      // 0x5C, App_Update counts it down by the frame time before updating the stacks
    int32_t ignoresStoppedWorld; // 0x60, while set App_Update never tells the scenes the world's stopped
};

// The game's app; vtable 0x8214BE70, 104 bytes on the Xbox.
struct GameApp : App
{
    int32_t RegisterGameClasses() override; // 0x8255BFF0
    int32_t UnregisterGameClasses() override; // 0x8255C018
    void OnStarted() override;    // 0x8255BFB0
    void OnShutdown() override;    // 0x8255BFB8

    uint8_t unk64[4];
};

// An XUI resource protocol serving "assetMan://" paths from assets; vtable 0x82121030.
struct AssetManagerProtocol
{
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    virtual void AddRef();                        // 0x823B6570
    virtual int32_t Release();                        // 0x823B6580, the release
    virtual const char16_t* GetName();            // 0x823B6598
    virtual int32_t CanRegister();                        // 0x826B9BD0
    virtual int32_t OnRegister();                        // 0x823B65A8
    virtual int32_t Open(const char16_t* path, struct AssetStream** stream); // 0x823B6498
    virtual int32_t vf6();                        // 0x82A5A990, XUI: E_NOTIMPL

    int32_t refCount; // 0x04, the references
};

// A read stream over a whole asset; vtable 0x8212104C, 28 bytes on the Xbox.
struct AssetStream
{
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    AssetStream(AssetManagerProtocol* protocol, const AssetId* id); // 0x823B65E0
    virtual void AddRef();                                   // 0x823B6730
    virtual int32_t Release();                               // 0x823B6740
    virtual AssetManagerProtocol* GetProtocol();             // 0x828C35C8
    virtual int32_t SetProtocol(AssetManagerProtocol* protocol); // 0x823B6790
    virtual uint32_t GetTotalSize();                         // 0x82B6D870
    virtual uint32_t GetRemaining();                         // 0x823B67F8
    virtual int32_t Read(void* out, uint32_t size, uint32_t* read); // 0x823B6858
    virtual int32_t Seek(uint32_t origin, int32_t offset);   // 0x823B68C8
    virtual int32_t GetMemory(const uint8_t** data);         // 0x82656BD8
    virtual int32_t ReleaseMemory();                         // 0x823B6808
    virtual int32_t vf10();                                  // 0x826B9BC8
    virtual ~AssetStream();                                  // 0x823B66E0, its deleting form 0x823B6690

    AssetManagerProtocol* ownerProtocol; // 0x04
    int32_t refCount;                    // 0x08, the references
    const uint8_t* assetData;            // 0x0C, the asset's data
    uint32_t assetSize;                  // 0x10, its size, from the asset's word at 0x08
    uint32_t readPosition;               // 0x14, the read position
    AssetId assetId;                     // 0x18
};

// What every XUI asset description starts with, enough for XuiAsset_GetPaths.
struct XuiAssetHead
{
    uint32_t kind;         // 0x00, its kind: 1 scene, 2 skin, 3 font
    uint32_t packageIndex; // 0x04, its package in g_xuiPackages
    char name[0x104];      // 0x08, its name
    uint32_t folder;       // 0x10C, its folder: 0 "banjox", 1 "common", 2 "banjoxdlc"
};
static_assert(sizeof(XuiAssetHead) == 0x110);

// A scene's description, 288 bytes.
struct XuiSceneDesc : XuiAssetHead
{
    uint32_t blocksWorldInput;      // 0x110, set for the scenes SceneStacks::blockingSceneCount counts
    uint32_t pausesWithWorld;       // 0x114, while set an inactive scene keeps navigating, and an update pauses it
    uint32_t drawsWithStoppedWorld; // 0x118, while set it draws though the frontend world isn't at state 1
    uint32_t drawsInSecondGroup;    // 0x11C, which of App's two render callbacks draws it
};
static_assert(sizeof(XuiSceneDesc) == 288);
constexpr int kXuiSceneCount = 107;
extern const XuiSceneDesc g_xuiScenes[kXuiSceneCount]; // 0x82D90EC8, indexed by the top 16 bits of a scene id

// The other XUI asset descriptions, 536 bytes: the skin at 0x82D98728 and the typefaces at g_typefaceAssets.
struct XuiAssetDesc : XuiAssetHead
{
    char familyOrPrefix[0x104]; // 0x110, a typeface's family name, or the skin's visual prefix
    uint32_t fontSizeBits;      // 0x214, a typeface's float size; for the skin, whether its canvas hears message 9
};
static_assert(sizeof(XuiAssetDesc) == 536);

// What XuiRenderInitShared's texture loader fills, 28 bytes on the Xbox.
struct XuiTextureInfo
{
    uint32_t width;  // 0x00, the width
    uint32_t height; // 0x04, the height
    uint32_t depth;  // 0x08, 1
    uint32_t levelCount;  // 0x0C, 1
    uint32_t usage;  // 0x10, 0
    uint32_t format; // 0x14, the D3D format
    uint32_t resourceType;  // 0x18, 3
};

constexpr uint32_t kNoScene = 0xFFFFFFFF;
constexpr uint8_t kSharedSceneSlot = 255;

// XUIMessage, 32 bytes on the Xbox.
struct XuiMessage
{
    uint32_t size;         // 0x00, the size
    uint32_t id;           // 0x04, the message id
    int32_t isHandled;     // 0x08, set once a handler took it
    uint32_t dataSize;     // 0x0C, the data size
    void* payload;         // 0x10, the data
    int32_t isForTopScene; // 0x14, App_BroadcastToSceneStack sets it for the top scene only
    int32_t isKeyConsumed; // 0x18
    uint32_t isWorldStopped; // 0x1C
};

// What the scene's own render pass draws through: 60 zeroed bytes, Mem_Alloc'd on the Xbox.
struct UISceneRenderTarget
{
    uint8_t unk00[0x1C];
    int32_t unk1C;     // 0x1C, 0
    uint8_t unk20[0x14];
    D3DTexture* texture; // 0x34, the scene's renderTexture
    uint8_t unk38[4];
};

// The game's XUI scene class (vtable 0x82158928); offsets in comments are the Xbox's.
// XuiCpp_ObjectProc hands it XUI's messages and XuiCppScene_DestroyInstance deletes it.
struct UIScene
{
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    explicit UIScene(int32_t sceneIndex);                // 0x823B2C10
    virtual int32_t ObjectProc(XuiMessage* message);     // 0x823AF840, ProcessMessage
    virtual int32_t ProcessMessage(XuiMessage* message); // 0x82254F30
    virtual bool IsActive();                             // 0x823B3B08
    virtual ~UIScene();                                  // 0x823B2D00, its deleting form 0x823B3B30
    virtual int32_t OnInit(const void* data);            // 0x826B9BD0; the open params' initData, nonzero once set up
    virtual void OnDestroy();                                  // 0x824E3AD0, when its XUI object goes
    virtual void Update(float frameTime);                   // 0x824E3AD0, each frame it's active
    virtual void OnTransitionIn();                       // 0x825BA310
    virtual void OnTransitionOut(bool destroysScene);    // 0x823B3168, true for a transition of kind 2
    virtual void OnTransitionedOut();                                  // 0x824E3AD0, when it's left at state 5
    virtual int32_t OnHoldStart();                              // 0x826B9BD0
    virtual int32_t OnHoldEnd();                              // 0x826B9BD0
    virtual int32_t OnPress(void* source, int32_t unk, uint8_t user); // 0x826B9BD0, a press notify; nonzero takes it
    virtual int32_t OnPressing(void* source, int32_t unk, uint8_t user); // 0x826B9BD0, notify 7; nonzero takes it
    virtual int32_t OnSetFocus(void* oldFocus);                 // 0x826B9BC8, once it has the focus; nonzero takes it
    virtual int32_t OnKillFocus(void* newFocus);                 // 0x826B9BC8, once it lost the focus; nonzero takes it
    virtual void* OnNavigate(void* target, void* from);         // the navigation's target, which it may change; Havok's slot
    virtual void OnWorldMessage(void* message);                     // 0x824E3AD0, the world message 0x08000004 carries
    virtual void OnWorldReturned(uintptr_t world);          // 0x823B33B8
    virtual void OnWorldLeft(uintptr_t world);                   // 0x823B33D0
    virtual int32_t vf20();                               // 0x826B9BC8
    // A Mem_Alloc'd copy of its state, the scene index first.
    virtual void* SaveState();                                 // 0x826B9BC8
    virtual void RestoreState(const void* state);                 // 0x824E3AD0, takes back what SaveState gave

    void* object;   // 0x04, its XUI handle
    uintptr_t ownerWorld; // 0x08, the world it belongs to, from the open params
    int32_t isReady;         // 0x0C, set once it's initialised and while its world is there
    Vec4 worldPoint;         // 0x10, the world point UIScene_GetWorldPointRect places it at
    int32_t sceneIndex;      // 0x20, its scene index; WorldLevel_OnUpdateEnd steps the full-viewport scene at 33 and 75
    int32_t transitionState; // 0x24, its state: 0 shown, 1 to 4 transitioning, 5 gone; the draw callbacks skip it at 5
    App* app;                // 0x28, the app it belongs to
    const XuiSceneDesc* description; // 0x2C, its g_xuiScenes entry
    int32_t hasChangedState;       // 0x30, set by the start menu's first state change; later ones play a sound
    int32_t initResult;            // 0x34, what OnInit returned
    int32_t skipsDisabledControls; // 0x38, XuiControl_FindNavigation's flags
    int32_t skipsHiddenControls;   // 0x3C
    int32_t isOnSceneStacks;       // 0x40, set while it's on the app's scene stacks
    int32_t usesSceneStacks;       // 0x44, its transitions put it on and take it off the stacks while set
    int32_t isInitialised;         // 0x48, MessageBoxes_Prune forgets a message box once it's clear
    int32_t isPaused;              // 0x4C, set while the world's stopped and it pauses with it
    int32_t skipsDrawing;          // 0x50, the draw callbacks skip the scene while it's set
    int32_t hideCount;             // 0x54, MessageBox_HideDuringTransition changes it; XUI skips drawing it while set
    uint32_t lastDrawFrame; // 0x58, the frame it last drew on
    GameWorld* lastDrawWorld; // 0x5C, the frontend world then
    int32_t drawsOncePerFrame; // 0x60, from the open params: it draws once a frame at most
    uint32_t atBottom;         // 0x64, likewise: it goes to the bottom of its stack
    uint8_t userIndex;         // 0x68, its player slot, or 255 for the shared stack
    uint8_t unk69[3];
    uint32_t sceneId;      // 0x6C, its scene id on the scene stacks
    uint32_t childSceneId; // 0x70, a child scene's id, closed along with it; a tab's is its tab scene's
    uint32_t* tabSceneIds; // 0x74, the scene ids of its tabs, Mem_Alloc'd
    void* lastNavigatedControl;    // 0x78, the control it last navigated to
    UISceneRenderTarget* renderTarget; // 0x7C, its own render pass
    D3DTexture* renderTexture; // 0x80, what its own render pass resolves into
    int32_t hasOwnRenderPass; // 0x84, from the open params: it draws into its own render pass
    int32_t renderWidth;      // 0x88, its render pass's width
    int32_t renderHeight;     // 0x8C, its render pass's height
    uint32_t horizontalAlign; // 0x90, how its rect sits on the point across: 0 from it, 1 centred, 2 ending at it
    uint32_t verticalAlign;   // 0x94, and down
    float unk98;                // 0x98, 1
    float unk9C;                // 0x9C, 1
    int32_t isPointOnScreen;    // 0xA0, UIScene_DrawAtWorldPoint skips it while clear
    int32_t unkA4;              // 0xA4
    int32_t hadSelectionChange; // 0xA8, set by the first notify 4
    int32_t muteCount;          // 0xAC
    uint8_t isDestroyed;        // 0xB0, LoadingScreen_PumpUi skips the scene while it's set
};

// Message 29's data: the transition's kind, 1 to 4, and at mode how it was started.
struct XuiTransitionData
{
    int32_t kind;      // 0x00
    int32_t isPlaying; // 0x04
    int32_t mode;      // 0x08, 2 is handed on to OnTransitionOut
};

// Message 14's data: the notify's kind, its source and its own data.
struct XuiNotifyData
{
    int32_t kind;   // 0x00
    void* source;   // 0x04, the control it came from
    void* dataSize; // 0x08
    void* payload;  // 0x0C, a press's user byte, or notify 7's XuiPressingData
};

// Notify 7's own data.
struct XuiPressingData
{
    uint8_t repeatBytes[4]; // 0x00
    int32_t blocksPress;    // 0x04, the scene sets it when it won't take the notify
    uint8_t userIndex;      // 0x08, the user
};

// Message 2022's data: a navigation from a control and where it ends up.
struct XuiNavigateData
{
    uint32_t direction; // 0x00, the direction: 0 up, 1 down, 2 left, 3 right, 4 and 5 the tab order on and back
    void* source;      // 0x04, the control it starts from
    void* target;      // 0x08, the control it goes to
    int32_t isStopped; // 0x0C, set to stop it
};

// The Common_Shared_Loading scene (vtable 0x82120C58), 192 bytes on the Xbox.
struct CommonSharedLoading : UIScene
{
    CommonSharedLoading() : UIScene(106) {}
    int32_t OnInit(const void* data) override; // 0x825B2628
};

// What a CommonSharedVideo scene is opened with: the movie and who to tell when it ends.
struct CommonSharedVideoParams
{
    const AssetId* movieId;       // 0x00
    void (*onEnd)(void* context); // 0x04
    void* endContext;             // 0x08, its context
};

struct Movie;

// What the movie's callbacks get: the scene's video, the movie and the scene's params' callback.
struct CommonSharedVideoContext
{
    void** videoElement;          // 0x00, the scene's
    Movie* movie;                 // 0x04
    void (*onEnd)(void* context); // 0x08, called once the movie ends
    void* endContext;             // 0x0C, its context
};

// The CommonSharedVideo scene (vtable 0x82120CE8), 224 bytes on the Xbox: a movie in its Video element.
struct CommonSharedVideo : UIScene
{
    CommonSharedVideo() : UIScene(0) {}
    ~CommonSharedVideo() override;             // 0x823B5008
    int32_t OnInit(const void* data) override; // 0x823B5060
    void OnDestroy() override;                       // 0x823B5158

    uint8_t unkB1[0x13];
    void* videoElement = nullptr; // 0xC4, its Video element
    Movie* playingMovie;          // 0xC8
    CommonSharedVideoContext movieContext; // 0xCC
};

// The Xui_IngameContainer_c scene IngameView_FromPlayer finds for a player (vtable 0x8215A9C0), 448 bytes on the
// Xbox. The SP and MP containers (vtable 0x8215AAC0) differ only by their scene index.
struct IngameView : UIScene
{
    explicit IngameView(int32_t sceneIndex);   // 0x825B24E8; 0x825B23A8 is the same with scene index 2
    int32_t OnInit(const void* data) override; // 0x825B2628, shared with CommonSharedLoading
    void OnDestroy() override;                       // 0x825B2640

    uint8_t unkB1[0xF];
    uint32_t sceneIds[30]; // 0xC0-0x134, scene ids IngameView_CloseViewportScenes closes
    uint32_t previewerSceneId; // 0x138, a scene the open component infos hold up
    int32_t unk13C = 255; // 0x13C
    int32_t garageHideCount = 0;         // 0x140, IngameView_HoldGarageHidden's; the first and last move sceneIds[0]'s
    int32_t countdownHideCount = 0;      // 0x144, whether the countdown holds its scene up
    int32_t vehicleDialsHideCount = 0;   // 0x148, open full viewports; the first raises sceneIds[2]'s
    int32_t crossHairHideCount = 0;      // 0x14C, open countdowns; the first and last move sceneIds[3]'s
    int32_t rewindDialHideCount = 0;     // 0x150, whether the rewind dial holds its scene up
    int32_t loadVehicleHideCount = 0;    // 0x154, whether the load-vehicle display holds its scene up
    int32_t challengeStartHideCount = 0; // 0x158, open load-vehicle displays; the first raises sceneIds[6]'s
    uint8_t unk15C[4] = {};
    int32_t msgBoxHideCount = 0;           // 0x160, whether the message box holds its scene up
    int32_t listMsgBoxHideCount = 0;       // 0x164, handed to the scene of its list message box
    int32_t faceButtonMenuHideCount = 0;   // 0x168, whether the face button menu holds its scene up
    int32_t returnUIHideCount = 0;         // 0x16C, likewise for the return UI
    int32_t buttonMenuHideCount = 0;       // 0x170, likewise for the full button menu; the second counts itself in it
    int32_t secondButtonMenuHideCount = 0; // 0x174, whether the second full button menu holds its scene up
    int32_t dialogHideCount = 0;           // 0x178, whether the dialog scenes hold their scene up
    int32_t challengeScoreHideCount = 0;   // 0x17C, likewise for the challenge score and time
    int32_t scoreTimeAwardHideCount = 0;   // 0x180, likewise for the score and time award
    int32_t editorDisplayHideCount = 0;    // 0x184, open component infos; the first raises sceneIds[18]'s
    int32_t hudIndicatorsHideCount = 0;    // 0x188, open full viewports; the first raises sceneIds[19]'s
    int32_t garageModeHideCount = 0;       // 0x18C, whether the garage mode display holds its scene up
    int32_t componentInfoHideCount = 0;    // 0x190, whether the component info holds its scene up
    uint8_t unk194[4] = {};
    int32_t healthIndicatorHideCount = 0; // 0x198, open full viewports; the first raises sceneIds[23]'s
    int32_t fullViewportHideCount = 0;    // 0x19C, IngameView_HoldFullViewportHidden's; the first and last move sceneIds[24]'s
    int32_t infoPointHideCount = 0;       // 0x1A0, likewise for the info point display
    int32_t introMovieHideCount = 0;      // 0x1A4, likewise for the intro movie
    int32_t mpTimerHideCount = 0;         // 0x1A8, open dialogs; closing the last one releases sceneIds[27]
    int32_t notesDisplayHideCount = 0;    // 0x1AC, whether the notes display holds its scene up
    int32_t finishPositionsHideCount = 0; // 0x1B0, likewise for the finish positions
    int32_t previewerHideCount = 0;       // 0x1B4, open component infos; the first raises previewerSceneId's
};

int32_t Xui_IngameContainer_c_CreateInstance(void* object, void** instance);      // 0x825B2328
int32_t Xui_IngameContainer_SP_CreateInstance(void* object, void** instance);     // 0x825B2DD8
int32_t Xui_IngameContainer_MPHorz_CreateInstance(void* object, void** instance); // 0x825B2CB8
int32_t Xui_IngameContainer_MPVert_CreateInstance(void* object, void** instance); // 0x825B2D48

// The Xui_IngameView_SP_c scene (scene 8, vtable 0x82004198), 208 bytes on the Xbox: one player's viewport.
struct IngameViewSP : UIScene
{
    IngameViewSP() : UIScene(8) {}
    int32_t OnInit(const void* data) override; // 0x825D7D78
    void OnDestroy() override;                       // 0x825D7E30

    uint8_t unkB1[0xF];
    uint32_t containerSceneId = kNoScene; // 0xC0, its "Scene_Viewport_0" container
};

// The Xui_IngameView_MPHorz_c and MPVert_c scenes (scenes 9 and 10, vtables 0x821608C0 and 0x82160920), 208 bytes
// on the Xbox: two players' viewports, split across or down.
struct IngameViewMP : UIScene
{
    explicit IngameViewMP(int32_t sceneIndex) : UIScene(sceneIndex) {}
    int32_t OnInit(const void* data) override; // 0x825D7978 and 0x825D7B38
    void OnDestroy() override;                       // 0x825D7C58, shared

    uint8_t unkB1[0xF];
    uint32_t firstContainerSceneId = kNoScene;  // 0xC0, its "Scene_Viewport_0" container
    uint32_t secondContainerSceneId = kNoScene; // 0xC4, its "Scene_Viewport_1" container
};

int32_t Xui_IngameView_SP_c_CreateInstance(void* object, void** instance);     // 0x825D7CE0
int32_t Xui_IngameView_MPHorz_c_CreateInstance(void* object, void** instance); // 0x825D78D8
int32_t Xui_IngameView_MPVert_c_CreateInstance(void* object, void** instance); // 0x825D7A98

// What XuiMsgInit_FromKeystroke fills, 52 bytes on the Xbox: the message, its 16 bytes of data, the focus.
struct XuiKeystrokeMessage
{
    XuiMessage message;
    uint8_t keyData[0x10]; // 0x20
    void* focus;           // 0x30
};
// What App_BroadcastWorldMessage sends, 36 bytes on the Xbox: the XUI message, then the world message.
struct XuiWorldMessage
{
    XuiMessage message;
    void* worldMessage; // 0x20
};
// 20 bytes on the Xbox; XuiMessage_InitDefaultRender fills it with (object, -1, 1, 0, 0).
struct XuiRenderData
{
    void* deviceContext;     // 0x00
    int32_t colour;          // 0x04
    int32_t blendMode;       // 0x08
    int32_t colourWriteMask; // 0x0C
    int32_t renderFlags;     // 0x10
};

extern int32_t g_worldInputBlockCount; // the scene stacks whose blocksWorldInput is set
extern void* g_sceneBaseClass; // the XuiScene class
extern void* g_sceneClass;     // the XuiClass_Scene class

bool App_CloseScene(App* app, const uint32_t* sceneId, int32_t destroy); // 0x823B7BD8
void* App_FindScene(App* app, uint32_t sceneId);                         // 0x822290B8
UIScene* App_FindSceneInstance(SceneTable* table, uint32_t sceneId);     // 0x82247D30
void UIScene_CloseSceneHandle(UIScene* scene, uint32_t* sceneId, int32_t destroy); // 0x825B2970
void UIScene_CloseChildScene(UIScene* scene);                                      // 0x823B37F0
void UIScene_Destroy(UIScene* scene, int32_t closeChildren);                  // 0x823B37A0
// The scene is loaded into the child element named childId, or into the scene itself when there's none.
void UIScene_LoadChildScene(UIScene* scene, const char16_t* childId, int32_t sceneIndex, uint32_t* sceneId,
                            uint8_t slot, uintptr_t ownerWorld, uint32_t secondBackScene, uint32_t firstBackScene, const void* initData,
                            uint32_t drawsOncePerFrame); // 0x823B3868
UIScene* UIScene_LoadChildSceneIfNeeded(UIScene* scene, const char16_t* childId, int32_t sceneIndex,
                                        uint32_t* sceneId, Profile* player, int32_t hold, const void* initData,
                                        uint32_t secondBackScene, uint32_t firstBackScene); // 0x825B2B78
bool UIScene_Close(UIScene* scene);                                         // 0x823B36D0
bool UIScene_GoBack(UIScene* scene);                                         // 0x823B3630, back to the child
void XuiMessage_InitDefaultRender(XuiMessage* message, XuiRenderData* data, void* object);   // 0x823B2BA0
void App_SendToChildScenes(void* object, XuiMessage* message);           // 0x823B7E50
UIScene* UIScene_FromObject(void* object);                               // 0x82228ED0
// The element's position summed up through its parents: position[0] is x, position[1] y.
void XuiElement_GetAbsolutePosition(void* element, float* position);     // 0x8223D098
void UIScene_UnregisterFocus(UIScene* scene);                            // 0x823B31F0
void UIScene_RegisterFocus(UIScene* scene);                              // 0x823B3180
void LoadingScreen_PumpUi(App* app);                                     // 0x823B7660
void App_DrawScenes(App* app, uint32_t pass, bool firstGroup);       // 0x821D7858
void SceneTableEntry_DrawAtWorldPoint(void* entry, void* context);                     // 0x823B7F68
void UIScene_CloseIfOfWorld(void* entry, void* context);                      // 0x823B7C68
void Scene_OnWorldReturned(void* entry, void* context);               // 0x823B7CE8, context is the world
void Scene_OnWorldLeft(void* entry, void* context);                      // 0x823B7D58, context is the world
void UIScene_DrawAtWorldPoint(UIScene* scene);                          // 0x8223D808
float UIScene_GetWorldPointRect(UIScene* scene, int32_t* rect); // 0x823B3950
void App_SendToScene(void* entry, void* context);                        // 0x823B7DC8
void Scene_DrawIfInFirstGroup(void* entry, void* context);            // 0x823B7FB8
void Scene_DrawIfInSecondGroup(void* entry, void* context);            // 0x823B8070

using SceneTableCallback = void (*)(void* entry, void* context);
void App_Update(App* app); // 0x82247880
uint32_t App_LoadScene(App* app, int32_t scene, void** object, SceneOpenParams* params, uint32_t secondBackScene,
                       uint32_t firstBackScene); // 0x823B7A60
uint32_t App_OpenScene(App* app, int32_t scene, const void* initData, uint32_t slot, uintptr_t ownerWorld, uint32_t secondBackScene,
                       uint32_t firstBackScene, uint32_t drawsOncePerFrame, uint32_t atBottom); // 0x823B7B50
void SceneTable_ForEach(SceneTable* table, SceneTableCallback callback, void* context); // 0x82228C08
SceneTableEntry* SceneTable_Find(SceneTableBucket* bucket, uint32_t sceneId);         // 0x82228E38
void SceneTableBucket_EndWalk(SceneTableBucket* bucket);                              // 0x82228C88
int GameApp_CompareHandles(const void* a, const void* b);                             // 0x823BADC0
int32_t SceneStacks_StackFor(uint8_t slot);                                                  // 0x823BA600
int32_t App_BroadcastToSceneStack(SceneStacks* stacks, XuiMessage* message, uint8_t slot);   // 0x823BA7A8
void App_UpdateStack(App* app, uint32_t index, bool worldStopped);                           // 0x82247D88
void SceneStacks_Push(SceneStacks* stacks, uint32_t sceneId, uint8_t slot, uint32_t atBottom); // 0x823BA8B0
void SceneStacks_Remove(SceneStacks* stacks, uint32_t sceneId, uint8_t slot);                // 0x823BA9D8
void SceneStacks_Update(SceneStacks* stacks, void* object);                                  // 0x822486C8
void IngameView_CloseViewportScenes(ViewportLayoutStack* owner, ViewportLayoutEntry* entry);                                // 0x823B8348
bool SceneTable_Remove(SceneTableBucket* bucket, uint32_t* sceneId);                         // 0x823BABF0
bool SceneStacks_IsFocusTarget(SceneStacks* stacks, uint32_t sceneId, uint8_t slot);         // 0x823BA680

// UIScene's message handlers.
int32_t UIScene_OnInitMessage(UIScene* scene, SceneOpenParams* const* data, int32_t* handled); // 0x823B2D60
int32_t UIScene_OnDestroy(UIScene* scene);                                                   // 0x823B2FA0
void UIScene_SetState(UIScene* scene, int32_t state);                                        // 0x823B3048
int32_t UIScene_OnTransitionStart(UIScene* scene, const XuiTransitionData* data);            // 0x823B30A8
int32_t UIScene_OnPressNotify(UIScene* scene, void* source, const uint8_t* user, int32_t* handled); // 0x823B3240
int32_t UIScene_OnPressingNotify(UIScene* scene, void* source, XuiPressingData* data, int32_t* handled);   // 0x823B32F8
int32_t UIScene_OnNavigate(UIScene* scene, XuiNavigateData* data, int32_t* handled);         // 0x823B33E8
void UIScene_CreateRenderTarget(UIScene* scene, float width, float height);                  // 0x823B34C8
void UIScene_FitRenderTexture(UIScene* scene); // makes its texture, and again once the picture has other lines
void UISceneRenderTarget_SetTexture(UISceneRenderTarget* target, D3DTexture* texture);    // 0x82BC4D70
int32_t UIScene_SkipRender(UIScene* scene, int32_t* handled);                                // 0x82255298
uint32_t UIScene_XuiGetInstance(void* object);                                               // 0x821EE1B0, its tabs

// The Common_Shared_Loading and CommonSharedVideo classes.
void Common_Shared_Loading_RegisterClasses();                                // 0x823B4DD0
int32_t Common_Shared_Loading_CreateInstance(void* object, void** instance); // 0x823B4EF8
int32_t CommonSharedVideo_CreateInstance(void* object, void** instance);     // 0x823B4F88
void CommonSharedVideo_OnMovieStateChange(void* context);                          // 0x823BAF70
void CommonSharedVideo_StopTimerOnceStopped(void* context);                                    // 0x823BB080
extern void* g_buttonBaseClass;        // 0x82E0BC18, the XuiButton class
extern void* g_buttonClass;            // 0x82E0BC1C, the XuiClass_Button_c class
extern void* g_sharedLoadingBaseClass; // 0x82E0BC60, the XuiScene class
extern void* g_sharedLoadingClass;     // 0x82E0BC64, the Common_Shared_Loading class
extern void* g_sharedVideoBaseClass;   // 0x82E0BC68, the XuiScene class
extern void* g_sharedVideoClass;       // 0x82E0BC6C, the CommonSharedVideo class

// One of the 19 XUI packages, 32 bytes on the Xbox; XuiPackage_Load fills it.
struct XuiPackageSlot
{
    const char* name;        // 0x00, its name
    const char* loadedBy;    // 0x04, the name it was last loaded by
    uint32_t staysLoaded;    // 0x08
    void* loadedData;        // 0x0C, its data while loaded
    uint32_t loadedSize;     // 0x10, its size
    const char* assetName;   // 0x14, its asset name
    Array* cacheFiles;       // 0x18, the assets loaded with it, sorted
    uint32_t cacheFileCount; // 0x1C, their count
};
constexpr int kXuiPackageCount = 19;
extern XuiPackageSlot g_xuiPackages[kXuiPackageCount];
extern XuiAssetDesc g_skinAsset;         // the skin
extern XuiAssetDesc g_typefaceAssets[2]; // the typefaces, the default first

struct TextureRecord;
int32_t XuiPackage_Load(int32_t package, const char* name);         // 0x823B5D78, whether it's loaded
void XuiPackage_Unload(int32_t package);                            // 0x823B5E28
TextureRecord* XuiPackage_FindTexture(const AssetId* id);           // 0x823B62B0, adds a reference to its D3D texture
bool XuiTypeface_Register(App* app, int32_t index, bool isDefault); // 0x823B7828
// The paths XUI loads an asset from, 259 characters at most; loadedBy names the package if it has to be loaded.
void XuiAsset_GetPaths(const XuiAssetHead* asset, uintptr_t loadedBy, char16_t* basePath, char16_t* scenePath); // 0x823B7950

struct D3DTexture;
SceneTable* SceneTable_Create(SceneTable* table);                        // 0x823BADF0
void SceneStack_CloseAllScenes(SceneTable* table, int32_t bucket);       // 0x823BAE98
void SceneTableBucket_Clear(SceneTableBucket* bucket);                // 0x823BACF8
int32_t GameApp_InitXui(App* app);                                       // 0x823B6AC0
int32_t GameApp_LoadTexture(void* device, const char16_t* name, XuiTextureInfo* info,
                            D3DTexture** texture);                       // 0x823B7188
int32_t XuiCanvas_BroadcastSkinChanged(void* canvas);                              // 0x823B6A40
void GameApp_Create(void* unk, App** app);                               // 0x8255C040
bool GameApp_Start(App* app);                                            // 0x823B7338
int32_t IngameAll_UnregisterClasses();                                   // 0x825A5398
int32_t MultiPlayerMenu_c_UnregisterClasses();                           // 0x82570A78
int32_t MainMenu_UnregisterClasses();                                    // 0x8255DA58
