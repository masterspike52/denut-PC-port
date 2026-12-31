#pragma once

#include <atomic>
#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/camera.h"
#include "game/content_albums.h"
#include "game/display.h"
#include "game/ui.h"

struct ViewportLayoutStack;
struct ViewportLayoutEntry;
struct Profile;

// The per-layout view (Xui_IngameView_SP_c, _MPHorz_c or _MPVert_c) IngameView_FromPlayer goes through.
struct IngameViewLayout : UIScene // 0x82228A88
{
    uint8_t unkB1[0xF];
    uint32_t containerScenes[2]; // 0xC0, a container scene id per viewport
};

constexpr int32_t kFullViewportBoggysGym = 33;
constexpr int32_t kFullViewportCommonShop = 75; // the CommonShop scene

struct GameWorld;

// What IngameView_ShowCountdown hands the countdown scene, 44 bytes on the Xbox.
struct ChallengeCountdownParams // 0x823B8AC8
{
    void (*onDone)(GameWorld* world, Profile* player); // 0x00, FinishedGame_OnResultsClosed in IngameView_ShowFinishedGameResults
    GameWorld* context;   // 0x04
    Profile* player;      // 0x08
    int32_t state;        // 0x0C, picks the scene's style
    int32_t rating;       // 0x10
    float result;         // 0x14
    int32_t isScore;      // 0x18
    const void* nameKey;  // 0x1C
    int32_t showsMedals;        // 0x20
    int32_t endsByItself; // 0x24
    uint32_t replayGame;  // 0x28
};

struct D3DTexture;

// The "XuiClass_DynamicTexture_c" control on "XuiControl" (vtable 0x821209A0), 76 bytes on the Xbox: what a dynamic
// texture view draws into. Offsets in comments are the Xbox's.
struct XuiClassDynamicTexture
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    XuiClassDynamicTexture();                               // inlined in its CreateInstance
    virtual int32_t ObjectProc(XuiMessage* message);    // UIScene's 0x823AF840, HandleMessage
    virtual int32_t HandleMessage(XuiMessage* message); // 0x823B09D0
    virtual ~XuiClassDynamicTexture();                      // 0x823B0A88, its deleting form 0x823B0A38

    void* object;              // 0x04, its XUI object
    App* app;                  // 0x08
    void* brush;               // 0x0C, texture's XUI brush
    D3DTexture* texture;       // 0x10
    D3DSurface* colourSurface; // 0x14, what it's drawn on, multisampled
    D3DSurface* depthSurface;  // 0x18, its depth
    D3DRect rect;              // 0x1C, all of the texture
    uint32_t width;            // 0x2C, its width in the menu, a multiple of 32
    uint32_t height;           // 0x30, its height, likewise
    uint32_t surfaceWidth;     // 0x34, the surfaces' width, in pixels
    uint32_t surfaceHeight; // 0x38, its rows
    void (*draw)(void* unk, void* data); // 0x3C, draws into it; BlueprintPreview_DrawTexture is one
    void* drawData;    // 0x40, draw's data
    int32_t cullMode;  // 0x44
    void* maskTexture; // 0x48, the dialog scenes' "dialogueMaskTexture" asset
};

int32_t XuiClass_DynamicTexture_c_CreateInstance(void* object, void** instance); // 0x823AEE30
XuiClassDynamicTexture* XuiClass_DynamicTexture_c_FromHandle(void* handle);         // 0x8255EDA0
// Makes the texture, the surfaces it's drawn on and its brush the size of its element, rounded up to 32.
int32_t XuiClass_DynamicTexture_c_CreateTextures(XuiClassDynamicTexture* texture);  // 0x823B0B08
// Calls its draw, then blends its maskTexture over what that drew.
void XuiClass_DynamicTexture_c_Render(XuiClassDynamicTexture* texture);             // 0x823B0CA0
extern void* g_dynamicTextureClass;     // 0x82E0BC24, the XuiClass_DynamicTexture_c class
extern void* g_dynamicTextureBaseClass; // 0x82E0BC20, the XuiControl class, with it

// What a dialog scene's modelView points to: the camera of a dynamic texture showing a model; offsets are the Xbox's.
struct DialogSceneView
{
    Matrix44 view;       // 0x00, the view; its last row is the speech box's offset
    Matrix44 projection; // 0x40, the projection
    Vec4 centre;         // 0x80, the model's bounds centre
    Vec4 lightDirection; // 0x90, a direction: where the side-on camera looks from, raised
    XuiClassDynamicTexture* target;  // 0xA0
    struct ModelInstance* model; // 0xA4, the model shown
    float angles[3];             // 0xA8
    uint8_t unkB4[8];
    uint32_t tint;           // 0xBC, a colour GaragePreviewer_c_SetBlock gives the block
    uint32_t colour;         // 0xC0, the colour the model is drawn with
    int32_t hasTint;         // 0xC4, set along with tint
    int32_t drawsSilhouette; // 0xC8, set to draw the model as a silhouette over the cleared texture
    uint8_t unkCC[4];
};

constexpr int kDialogFrameCount = 25;

// A scene showing a dialog's speech box (vtable 0x8215B0E8), 416 bytes on the Xbox; offsets in comments are the
// Xbox's.
struct DialogScene : UIScene
{
    explicit DialogScene(int32_t sceneIndex);  // 0x825B3078
    ~DialogScene() override;                   // 0x825B3170, its deleting form 0x825B3120
    int32_t OnInit(const void* data) override; // 0x825B31D8, from a DialogSceneParams
    void Update(float frameTime) override;        // 0x825B33E8

    uint8_t unkB1[0xF];
    struct SpeechBubble* speechBubble; // 0xC0, the "dialogText" bubble
    void* box = nullptr;             // 0xC4, its box element, "dialogBackground"
    void* topRightBox = nullptr;     // 0xC8, the box element of the other timeline set, "background2"
    void* scrollUpArrow = nullptr;   // 0xCC, "scrollUpArrow"
    void* scrollDownArrow = nullptr; // 0xD0, "scrollDownArrow", shown while the bubble waits to type more
    void* modelLeft = nullptr;       // 0xD4, "dialogModelLeft"
    void* modelRight = nullptr;      // 0xD8, "dialogModelRight", the one shown with isTopRight
    void* unkDC = nullptr;
    void* unkE0 = nullptr;
    void* continueIcon = nullptr;  // 0xE4, "dialogContinueIcon"
    DialogSceneView* modelView = nullptr; // 0xE8, Mem_Alloc'd
    int32_t textState; // 0xEC, its text's timeline state: 1 showing, 2 shown, 3 clearing, 0 cleared
    int32_t boxState;  // 0xF0, its box's timeline state: 1 opening, 2 open, 3 closing, 0 closed
    int32_t hasFocus = 0; // 0xF4, set while it holds the focus
    int32_t isTopRight; // 0xF8, picks its other set of timelines
    uint8_t unkFC[4];
    int32_t showsContinue; // 0x100
    int32_t growsToText = 0;     // 0x104
    int32_t mayShowContinue = 0; // 0x108, hasFocus, or showsContinue without isTopRight
    float targetGrowth = 0.0f; // 0x10C, how far its text scrolls, while growsToText is set
    float growth = 0.0f;       // 0x110, how much its box shrinks while growsToText measures the text
    void* maskTexture = nullptr; // 0x114, the "dialogueMaskTexture" asset
    int32_t callbackPending = 0; // 0x118, set while onFadedOut is due
    float fadeTime = 0.0f;       // 0x11C, the delay before it; while positive the model fades
    void (*onFadedOut)(struct Dialog* dialog, struct DialogLine* line) = nullptr; // 0x120
    struct Dialog* dialog = nullptr;   // 0x124, what onFadedOut works on
    struct DialogLine* line = nullptr; // 0x128
    uint8_t unk12C[4];
    int32_t framesFound = 0; // 0x130, set once frames is filled
    int32_t frames[kDialogFrameCount]; // 0x134, its timelines' frames
    uint8_t unk198[8];
};

// The Ingame_DialogDisplay_c, Frontend_DialogDisplay_c and Frontend_MultiPlayer_MenuTipsDialog_c scenes (vtable
// 0x8215B148), which add nothing to DialogScene.
struct DialogDisplay : DialogScene
{
    using DialogScene::DialogScene;
    ~DialogDisplay() override = default; // 0x825B3020, its deleting form
};

int32_t Ingame_DialogDisplay_c_CreateInstance(void* object, void** instance);                // 0x825B2E70
int32_t Frontend_DialogDisplay_c_CreateInstance(void* object, void** instance);              // 0x825B2F00
int32_t Frontend_MultiPlayer_MenuTipsDialog_c_CreateInstance(void* object, void** instance); // 0x825B2F90
void Ingame_DialogDisplay_c_RegisterClasses();                                                // 0x825B3AD0

// What IngameView_ShowDialog hands a dialog scene, 16 bytes on the Xbox.
struct DialogSceneParams // 0x823B8830
{
    int32_t isTopRight;       // 0x00, set for the top right scene
    uint32_t joinsSceneStack; // 0x04, the dialog's takesInput
    uint32_t showsContinue;   // 0x08, its boxSceneParams[0]
    uint32_t growsToText;     // 0x0C, its boxSceneParams[1]
};

// The VehicleDials_c scene (vtable 0x82004378), 224 bytes on the Xbox; offsets in comments are the Xbox's.
struct VehicleDials : UIScene
{
    VehicleDials() : UIScene(11) {}
    ~VehicleDials() override = default;        // 0x825D7520, its deleting form
    int32_t OnInit(const void* data) override; // 0x825D7578
    void* SaveState() override;                     // 0x825D75F0, a VehicleDialsState
    void RestoreState(const void* state) override;     // 0x825D7640

    uint8_t unkB1[0xF];
    void* unkC0 = nullptr;
    void* fuelDial = nullptr; // 0xC4, "fuelDial"
    void* unkC8 = nullptr;
    void* ammoDial = nullptr; // 0xCC, "ammoDial"
    int32_t showsFuel;        // 0xD0, set while fuelDial shows
    int32_t showsAmmo;        // 0xD4, set while ammoDial shows
    uint8_t unkD8[8];
};

// What VehicleDials' SaveState saves, 12 bytes on the Xbox.
struct VehicleDialsState
{
    int32_t sceneIndex; // 0x00, the scene index
    int32_t showsFuel;  // 0x04
    int32_t showsAmmo;  // 0x08
};

// The CrossHair_c scene (vtable 0x82160818), 192 bytes on the Xbox: a plain UIScene.
struct CrossHair : UIScene
{
    CrossHair() : UIScene(58) {}
    ~CrossHair() override = default; // 0x825D7758, its deleting form
};

void VehicleDials_SetFuelVisible(VehicleDials* dials, int32_t show); // 0x825D7688, shows or hides the fuel dial
void VehicleDials_SetAmmoVisible(VehicleDials* dials, int32_t show); // 0x825D76F0, shows or hides the ammo dial
int32_t VehicleDials_c_CreateInstance(void* object, void** instance); // 0x825D7408
int32_t CrossHair_c_CreateInstance(void* object, void** instance);    // 0x825D7490
void VehicleDials_c_RegisterClasses();                                 // 0x825D77B0

// What IngameView_ShowReturnUI hands the return UI scene, 0x110 bytes on the Xbox.
struct ReturnUIParams // 0x823B8D80
{
    char label[256];       // 0x00, the label
    int32_t showsBackIcon; // 0x100
    int32_t showsYIcon;    // 0x104
    int32_t priority;      // 0x108
    uint32_t isOnline;     // 0x10C, picks style 2 when set
};

// The return UI scene, ReturnUI_c (vtable 0x8215F028), 208 bytes on the Xbox.
struct ReturnUIScene : UIScene
{
    ReturnUIScene() : UIScene(22) {}
    int32_t OnInit(const void* data) override; // 0x825CB7C8, data is a ReturnUIParams

    uint8_t unkB1[0xF];
    void* returnText = nullptr; // 0xC0, the returnText element
    void* backIcon = nullptr;   // 0xC4, the returnIconBack element, shown by the params' showsBackIcon
    void* yIcon = nullptr;      // 0xC8, the returnIconY element, shown by the params' showsYIcon
    int32_t priority; // 0xCC, the params'; IngameView_ShowSkipPrompt leaves the scene up while it's above 1
};

// What IngameView_ShowNotesDisplay hands the notes display scene, 48 bytes on the Xbox.
struct NotesDisplayParams // 0x82554828
{
    int32_t itemIcon;     // 0x00
    int32_t worldIcon;    // 0x04
    int32_t tokenIcon;    // 0x08
    int32_t cycleStep;    // 0x0C
    int32_t cycleLength;  // 0x10
    int32_t total;        // 0x14
    float startDelay;     // 0x18
    float stayTime;       // 0x1C
    float stepInterval;   // 0x20
    int32_t closesItself; // 0x24
    int32_t before;       // 0x28, the value before
    int32_t after;        // 0x2C, the value after
};

constexpr int kScoreTimeAwardFrameCount = 6;

// The scene of class ScoreTimeAward_c (scene 53, vtable 0x8215F288), 256 bytes on the Xbox, in
// Container_ScoreTimeAward: the score and time bonuses as they're added. Offsets are the Xbox's.
struct ScoreTimeAwardScene : UIScene
{
    ScoreTimeAwardScene() : UIScene(53) {}
    int32_t OnInit(const void* data) override; // 0x825CBAA8
    void Update(float frameTime) override;        // 0x825CBB20

    uint8_t unkB1[0xF];
    void* scoreBonusText = nullptr; // 0xC0, the "scoreBonusText"
    void* timeBonusText = nullptr;  // 0xC4, the "timeBonusText"
    int32_t framesFound = 0;        // 0xC8, set once every named frame is found, so the timelines play
    int32_t frames[kScoreTimeAwardFrameCount]; // 0xCC, the score's start, end and done frames, then the time's
    int32_t scorePlaying; // 0xE4, set once a score is added, until its timeline is done
    int32_t timePlaying;  // 0xE8, likewise for a bonus
    int32_t scoreTotal;   // 0xEC, the score added up
    float timeTotal;      // 0xF0, the bonus added up
    uint8_t unkF4[0xC];
};

int32_t ScoreTimeAward_c_CreateInstance(void* object, void** instance); // 0x825CB9C8

// The scene of class NotesDisplay_c (scene 21, vtable 0x8215ED80), 352 bytes on the Xbox: a count running up or
// down to a new value beside its icons, sped up for the first half. Offsets are the Xbox's.
struct NotesDisplay : UIScene
{
    NotesDisplay() : UIScene(21) {}
    int32_t OnInit(const void* data) override; // 0x825CACE0, data is a NotesDisplayParams
    void Update(float frameTime) override;        // 0x8225A920
    void* SaveState() override;                     // UIScene_SaveSceneIndex

    uint8_t unkB1[0xF];
    void* countText = nullptr; // 0xC0, the "numNotes" text
    void* icons[23] = {};      // 0xC4, the icons: 13 item kinds, 9 worlds (the eighth is never found), then the token
    int32_t targetCount;    // 0x120, the value to count to
    int32_t halfwayCount;   // 0x124, halfway from count to it
    int32_t count;          // 0x128, the value shown
    float speed;            // 0x12C, the counting speed, never under 1
    int32_t holdCount;      // 0x130, the holds on it, raised by each update whose last argument is 0
    float stepTimer;        // 0x134, the time to the next step
    float stayTime;         // 0x138, how long it stays once done and unheld
    float stepInterval;     // 0x13C, the time between steps at speed 1
    int32_t itemIcon;       // 0x140, the item icon shown, 13 for none
    int32_t worldIcon;      // 0x144, the world icon, 9 for none
    int32_t tokenIcon;      // 0x148, the token icon, 1 for none
    int32_t firstCycleIcon; // 0x14C, the first item icon the steps cycle through, 13 without a cycle
    int32_t cycleStep;      // 0x150, the step in the cycle, -1 without one
    int32_t cycleLength;    // 0x154, the cycle's length
    int32_t total;          // 0x158, the total shown after the count, -1 for none
    uint8_t unk15C[4];
};

int32_t NotesDisplay_c_CreateInstance(void* object, void** instance); // 0x825CABD0
// With close set, closes the player's notes display; else lets go of one hold on it.
void IngameView_HideNotesDisplay(Profile* player, int32_t close); // 0x825549E8

// What IngameView_ShowScoreTimeAward hands the challenge score and time scene, 52 bytes on the Xbox.
struct ChalScoreTimeParams // 0x82553C78
{
    uint32_t showsTime;       // 0x00
    uint32_t showsScore;      // 0x04
    uint32_t showsRanking;    // 0x08
    uint32_t scoreIsPosition; // 0x0C
    uint32_t showsHealth;     // 0x10
    int32_t scoreIcon;        // 0x14
    uint32_t score;           // 0x18
    float time;               // 0x1C, the time
    uint32_t unk20;           // 0x20
    uint32_t rankMode;        // 0x24
    uint32_t lowerIsBetter;           // 0x28
    const uint32_t* barValues; // 0x2C, four values; 32 bits on the Xbox
    uint32_t isOnline; // 0x30, set for an online game
};

constexpr int kButtonMenuSlots = 4;

extern uint32_t g_loadVehicleScene;                      // the load-vehicle display's scene id, -1 while it's closed
extern int32_t g_shownButtonMenus[kButtonMenuSlots];     // per player slot, the button menus shown, -1 for none
extern int32_t g_buttonMenuShowCounts[kButtonMenuSlots]; // per player slot
extern void* g_ingameViewSpClass;         // the Xui_IngameView_SP_c class
extern void* g_ingameViewSpBaseClass;     // the XuiScene class, with it
extern void* g_ingameViewMpHorzClass;     // the Xui_IngameView_MPHorz_c class
extern void* g_ingameViewMpHorzBaseClass; // the XuiScene class, with it
extern void* g_ingameViewMpVertClass;     // the Xui_IngameView_MPVert_c class
extern void* g_ingameViewMpVertBaseClass; // the XuiScene class, with it

bool ViewportLayoutStack_HasPlayer(ViewportLayoutStack* owner, Profile* player);                                  // 0x822288B0
IngameView* IngameView_FromPlayer(ViewportLayoutStack* owner, ViewportLayoutEntry* entry, Profile* player);    // 0x82228A88
UIScene* IngameView_GetFaceButtonMenuScene(ViewportLayoutStack* owner, Profile* player);               // 0x823B98F0
UIScene* IngameView_GetFullButtonMenuScene(ViewportLayoutStack* owner, Profile* player);               // 0x823B9A50
UIScene* IngameView_GetReturnUIScene(ViewportLayoutStack* owner, Profile* player);                     // 0x823B99A0
UIScene* IngameView_GetIntroMovieScene(ViewportLayoutStack* owner, Profile* player);                   // 0x823BA290
UIScene* IngameView_GetScoreTimeAwardScene(ViewportLayoutStack* owner, Profile* player);               // 0x823B9D10
void ScoreTimeAwardScene_AddTimeBonus(ScoreTimeAwardScene* scene, float bonus);                     // 0x825CBD30
void ScoreTimeAwardScene_AddScoreBonus(ScoreTimeAwardScene* scene, int32_t score);             // 0x825CBC28
void IngameView_ShowReturnUI(ViewportLayoutStack* owner, Profile* player, const ReturnUIParams* params); // 0x823B8D80
void IngameView_ShowIntroMovie(Profile* player, int32_t kind);                            // 0x82558458
void IngameView_ShowBanjoHealthIndicator(Profile* player);                                // 0x82552168
void IngameView_ShowMap(Profile* player); // 0x8255A490, when the active level has a map texture
void IngameView_ShowVehicleDials(Profile* player);                                        // 0x8255BB78
void IngameView_HideVehicleDials(Profile* player);                                        // 0x8255BC10
void IngameView_SetCrossHairVisible(Profile* player, int32_t show, int32_t ammo);         // 0x8255BC98
UIScene* IngameView_ShowChallengeScoreTime(IngameView* view, Profile* player,
                                              const ChalScoreTimeParams* params); // 0x825B2858
void IngameView_ShowScoreTimeAward(Profile* player, uint32_t showsTime, uint32_t showsScore, uint32_t showsRanking, uint32_t scoreIsPosition,
                                   uint32_t showsHealth, const int32_t* scoreIcon, uint32_t rankMode, uint32_t score, float time,
                                   uint32_t unk20, const uint32_t* barValues, uint32_t unk28,
                                   uint32_t online); // 0x82553C78
int32_t IngameView_ShowSkipPrompt(Profile* player); // 0x8255B940, shows the skip prompt
int32_t IngameView_ShowBackPrompt(Profile* player, const char* label); // 0x8255B868, shows the label's prompt
UIScene* IngameView_GetChallengeScoreTimeScene(ViewportLayoutStack* owner, Profile* player);                        // 0x8225E4E8
void IngameView_HideReturnUI(ViewportLayoutStack* owner, Profile* player, int32_t destroy);              // 0x823B9450
UIScene* IngameView_GetDialogScene(ViewportLayoutStack* owner, Profile* player, bool first);           // 0x82260128
void IngameView_HideDialog(ViewportLayoutStack* owner, Profile* player, bool first);                  // 0x823B8E28
// The joinsSceneStack arguments end up in the scene's DialogSceneParams.
void IngameView_ShowDialog(ViewportLayoutStack* owner, Profile* player, bool first, uint32_t joinsSceneStack, uint32_t showsContinue,
                           uint32_t growsToText); // 0x823B8830
struct DialogSpeechBox;
void DialogSpeechBox_Hide(DialogSpeechBox* box, Profile* player);                      // 0x82554AA0, hides it
void DialogSpeechBox_SetGrowsToText(DialogSpeechBox* box, Profile* player, int32_t growsToText); // 0x82554EB0
// The box's scene for the side: its own one, or the player's dialog scene.
DialogScene* DialogSpeechBox_Scene(const DialogSpeechBox* box, Profile* player, bool first);
void DialogSpeechBox_OpenBox(DialogSpeechBox* box, Profile* player, bool first); // 0x82554B28, opens it
void DialogSpeechBox_ShowText(DialogSpeechBox* box, Profile* player, bool first); // 0x82554C00, shows its text
void DialogSpeechBox_HideText(DialogSpeechBox* box, Profile* player, bool first); // 0x82554DC0, clears its text
void DialogSpeechBox_CloseBox(DialogSpeechBox* box, Profile* player, bool first); // 0x82554CF0, closes it
bool DialogDisplay_PlayTimeline(DialogScene* scene, int32_t start, int32_t end);          // 0x825B3930
// While growsToText is set it only measures the text into targetGrowth and returns false.
bool DialogDisplay_ShowSpeechText(DialogScene* scene, const char16_t* text);             // 0x825B36D8
void DialogDisplay_SetRevealedLength(DialogScene* scene, int32_t shown, bool done);       // 0x825B3880
void XuiClassDynamicTexture_Clear(XuiClassDynamicTexture* target);                                   // 0x823B1100, clears it
void DialogSceneView_SetModel(DialogSceneView* view, struct ModelInstance* model, const float* offset,
                              const Vec4* unused, const Vec4* center, float radius); // 0x823B5200
// A view of the model for the dynamic texture, drawn through DialogSceneView_DrawModel; null model draws nothing.
DialogSceneView* DialogSceneView_Create(XuiClassDynamicTexture* target, struct ModelInstance* model, const float* offset,
                                      float radius, const Vec4* unused, const Vec4* center); // 0x823B5160
void DialogSceneView_DrawModel(void* unk, void* data); // 0x823B5600
void DialogSceneView_LookFrom(DialogSceneView* view, Vec4 position, Vec4 origin,
                                           Vec4 up); // 0x823B5340
void DialogSceneView_SetProjection(DialogSceneView* view, float nearZ, float farZ, float fovX,
                              float fovY); // 0x823B5530
void DialogSpeechBox_SetFocus(DialogSpeechBox* box, Profile* player, bool first, int32_t focus); // 0x82554FA8
UIScene* IngameView_GetCountdownScene(ViewportLayoutStack* owner, Profile* player);                   // 0x823B9580
void IngameView_HideCountdown(ViewportLayoutStack* owner, Profile* player, int32_t destroy);          // 0x823B90A0
void IngameView_ShowCountdown(ViewportLayoutStack* owner, Profile* player, const ChallengeCountdownParams* params); // 0x823B8AC8
void IngameView_HoldCrossHairHidden(IngameView* view, bool raise);                                       // 0x825B2A58
UIScene* IngameView_GetNotesDisplayScene(ViewportLayoutStack* owner, Profile* player);               // 0x823BA3F0
UIScene* IngameView_GetFinishPositionsScene(ViewportLayoutStack* owner, Profile* player);            // 0x823BA4A0
// What IngameView_ShowFinishPositions hands the scene, 8 bytes on the Xbox.
struct FinishPositionsParams
{
    int32_t rowCount;    // 0x00, the rows
    uint8_t showsScores; // 0x04, set to show the rows' scores
};
void IngameView_ShowFinishPositions(Profile* player, int32_t rows, bool scores);          // 0x82555070
void IngameView_HideFinishPositions(Profile* player);                                    // 0x82555128
void IngameView_HideScoreTimeAward(Profile* player);                                     // 0x82553E88
void IngameView_ShowNotesDisplay(Profile* player, int32_t itemIcon, int32_t worldIcon, int32_t tokenIcon, int32_t cycleStep,
                                 int32_t cycleLength, int32_t total, int32_t before, int32_t after, float startDelay,
                                 float stayTime, float stepInterval, int32_t closesItself); // 0x82554828
UIScene* IngameView_GetMsgBoxScene(ViewportLayoutStack* owner, Profile* player);                       // 0x823B9BB0
void IngameView_ShowMsgBox(ViewportLayoutStack* owner, Profile* player);                               // 0x823B8B98
UIScene* IngameView_GetFullButtonMenu2Scene(ViewportLayoutStack* owner, Profile* player);              // 0x823B9B00
void IngameView_ShowFullButtonMenu2(Profile* player, int32_t menus);                      // 0x82552F00
void IngameView_HideFullButtonMenu2(Profile* player, int32_t destroy);                    // 0x82552FE8
void FullButtonMenu2_ClearAllTexts(Profile* player);                                      // 0x825530B8
void FullButtonMenu2_SetALabel(Profile* player, const char* label);                     // 0x82553288
void FullButtonMenu2_SetBLabel(Profile* player, const char* label);                     // 0x825532F8
void IngameView_ShowMsgBoxText(Profile* player, const char16_t* text, MessageBoxTextSource source); // 0x8255A948
// Shows the player a message box with the text and one button labelled from the label.
void IngameView_ShowMsgBoxOneButton(Profile* player, const char16_t* text, const char* label, MessageBoxCallback onFirst,
                          void* firstData, int32_t onB, MessageBoxNotify notify, void* notifyData); // 0x8255A9D8
void IngameView_ShowMsgBoxTwoButtons(Profile* player, const char16_t* text, const char* first,
                                     MessageBoxCallback onFirst, void* firstData, const char* second,
                                     MessageBoxCallback onSecond, void* secondData); // 0x8255AAE0
void IngameView_HideMsgBox(Profile* player, int32_t destroy);                                // 0x8255AD38
void IngameView_HideButtonMenu(Profile* player, int32_t menus, int32_t destroy);          // 0x82552370
uint32_t ButtonMenu_FlagToIndex(int32_t menus);                                          // 0x825B2C00
void IngameView_ShowButtonMenu(Profile* player, int32_t menus);                          // 0x82552200
void FullButtonMenu_SetALabel(Profile* player, const char* label);                           // 0x82552510
void FullButtonMenu_SetBLabel(Profile* player, const char* label);                           // 0x82552580
void FullButtonMenu_SetRightBumperToInfo(Profile* player);                                           // 0x825526D0
void FullButtonMenu_SetXLabel(Profile* player, const char* label);                           // 0x825525F0
void FullButtonMenu_SetYLabel(Profile* player, const char* label);                             // 0x82552660
void FullButtonMenu_SetLeftBumperLabel(Profile* player, const char* label);                 // 0x82552728
void FullButtonMenu_SetBackLabel(Profile* player, const char* label);               // 0x82552788
void FullButtonMenu_SetAllLabels(Profile* player, const char* a, const char* b, const char* x, const char* y,
                                 const char* rightTrigger, const char* leftTrigger, const char* rightBumper, const char* leftBumper,
                                 const char* dPad, const char* back); // 0x825527F8
void FullButtonMenu_ClearAllTexts(Profile* player);                                      // 0x82552EB0
void FrontendLoadVehicleDisplay_Close(Profile* player, int32_t destroy);                  // 0x8255A2B8

// The face button menu's asset buttons, 0x1000, 0x2000 and 0x4000; the frame picks the texture's header.
struct Entity;
struct FaceButtonMenu;
void FaceButtonMenu_ReplaceTexture(void** asset, const AssetId* id, int32_t frame,
                                              void** brush); // 0x823B1450, a null or zero id clears it
void FaceButtonMenu_SetButtonAsset(FaceButtonMenu* menu, uint32_t button, const AssetId* id,
                                                int32_t frame); // 0x825B4418
void IngameView_SetFaceButtonAsset(Profile* player, uint32_t button, const AssetId* id,
                                      int32_t frame); // 0x825529E0
// Shows or dims the button's part of the player's face button menu.
void IngameView_SetFaceButtonOverlay(Profile* player, uint32_t button, int32_t state); // 0x82552A30
void IngameView_SetFaceButtonFromVehicle(Entity* vehicle, Profile* player, uint32_t button); // 0x82552AE8
void IngameView_SetAllFaceButtonsFromVehicle(Entity* vehicle, Entity* driver); // 0x82552B68
// Shows the driver's face button menu with the vehicle's asset buttons, or hides it.
void IngameView_UpdateFaceButtonMenu(Entity* driver); // 0x82552D70

struct Array;
struct ComponentInfoEntry;

// Called with its data and the setting or the component picked; closed is set when the scene was backed out of.
using ComponentInfoCallback = int32_t (*)(void* data, int32_t setting, ComponentInfoEntry* component,
                                          int32_t closed);

struct ModelInstance;
// Gives the RGBA colour the component's model shows in for the setting.
using ComponentColourCallback = void (*)(void* data, int32_t setting, ModelInstance* model, uint32_t* colour);
// Called each frame while the scene shows, with the setting and the model.
using ComponentFrameCallback = void (*)(void* data, int32_t setting, ModelInstance* model, float frameTime);

// What IngameView_ShowComponentInfo hands its scene, 32 bytes on the Xbox.
struct ComponentInfoParams // 0x823B8C38
{
    Array* components;      // 0x00, the components; the scene takes it
    int32_t listsSettings;  // 0x04, picks style 2; the scene lists the component's settings
    int32_t canToggleClass; // 0x08, with canPick picks style 3; the scene can toggle to the block's class
    int32_t canPick;        // 0x0C, the components can be picked
    ComponentInfoCallback onPicked;    // 0x10
    ComponentColourCallback getColour; // 0x14
    ComponentFrameCallback onFrame;    // 0x18
    void* callbackData;    // 0x1C, their data
};

// Called with its data, the blueprint picked and its price; closed is set when the display was backed out of.
using LoadVehicleCallback = int32_t (*)(void* data, const uint32_t* blueprint, uint32_t price, int32_t closed);

class BlueprintPreview;

// The IngameLoadVehicleDisplay_c scene (vtable 0x8215E078, 384 bytes on the Xbox); offsets in comments are the Xbox's.
struct IngameLoadVehicleDisplay : UIScene
{
    explicit IngameLoadVehicleDisplay(int32_t sceneIndex); // 0x825C3170
    ~IngameLoadVehicleDisplay() override;               // 0x825C3060, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825C2B40
    int32_t OnInit(const void* data) override;                      // 0x825C3238
    void OnDestroy() override;                                            // 0x825C35C0
    void Update(float frameTime) override;                             // 0x825C3D00
    void OnTransitionOut(bool unk) override;                        // 0x825C4740
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825C36B0

    uint8_t unkB1[0xC0 - 0xB1];
    void* selectedVehicleText = nullptr; // 0xC0, "selectedBlueprintText": the vehicle's number
    void* slash = nullptr;               // 0xC4, "slash"
    void* vehicleCountText = nullptr;    // 0xC8, "numBlueprintsText": the category's vehicle count
    void* vehicleNameText = nullptr;     // 0xCC, "vehicleTitleText": the vehicle's name
    void* titleText = nullptr;           // 0xD0, "BlueprintMenuText": the title
    void* categoryText = nullptr;        // 0xD4, "categoryText": the category's name
    void* dialsGroup = nullptr;          // 0xD8, "dialsGroup", shown while showsDials is set
    // 0xDC, the dials' titles: "powerTitleText", "fuelTitleText", "ammoTitleText", "weightTitleText",
    // "partsTitleText" and "strengthTitleText"
    void* dialTitles[6] = {}; // 0xDC
    void* dials[6] = {};    // 0xF4, the vehicle's status dials, in dialTitles's order ("powerDial" and so on)
    void* arrows = nullptr; // 0x10C, "arrows"
    void* leftArrow = nullptr; // 0x110, its "leftArrow"
    void* rightArrow = nullptr; // 0x114, its "rightArrow": shown with the vehicles unless showsDials is set
    void* categoryList = nullptr; // 0x118, "CategoryList"
    void* vehicleList = nullptr; // 0x11C, "BlueprintsList": the vehicles
    void* componentList = nullptr; // 0x120, "ComponentsList"
    void* backButton = nullptr; // 0x124, "backButton"
    void* componentsInfoButton = nullptr; // 0x128, "componentsInfoButton"
    void* toggleButton = nullptr; // 0x12C, "toggleButton"
    void* selectDeviceButton = nullptr; // 0x130, "selectDeviceButton"
    void* previewTexture = nullptr; // 0x134, "vehiclePreview": the dynamic texture the preview draws into
    void* notesHeader = nullptr; // 0x138, "notesHeader": shown for categories with showsPrices set
    BlueprintPreview* preview = nullptr;    // 0x13C, the vehicle's preview
    LoadVehicleCallback callback = nullptr; // 0x140
    void* callbackData = nullptr;           // 0x144, its data
    uint32_t mode = 0;           // 0x148, the mode: 0 load, 1 save, 2 delete, 3 buy, 4 awarded, 5 templates, 6 send
    AssetId vehicle = 0;         // 0x14C, the vehicle shown
    AssetId firstVehicle = 0;    // 0x150, the vehicle to pick first
    int32_t canPick = 0;         // 0x154, set while a vehicle may be picked
    int32_t isCategoryOpen = 0;  // 0x158, set once a category is open
    int32_t showsDials = 0;      // 0x15C, set while the dials show in place of the components list
    int32_t categoryCount = 0;   // 0x160, how many categories there are
    int32_t openCategory = 0;    // 0x164, the open category
    int32_t focusedList = 0;     // 0x168, the focused list: 0 categories, 1 vehicles, 2 components
    int32_t loadingVehicle = -1; // 0x16C, the vehicle still loading, or -1
    float lastNotifyTime = 0.0f; // 0x170, when the last list notify came
    int32_t needsRefill = 0;      // 0x174, FrontEnd_Get sets it here and on the frontend display; Update then refills
    int32_t saveSize = 0;         // 0x178, from IngameLoadVehicleDisplay_c_SetMenuMode
    uint8_t holdsWorldGroups = 0; // 0x17C, while set OnDestroy lowers the world's 0x60 counters
    uint8_t pickingDevice = 0;    // 0x17D, set while the storage device is picked; OnPressing takes nothing then
    uint8_t shownSaveState = 0;   // 0x17E, the blueprint save state's isIdle as the face buttons last saw it
    uint8_t isLeaving = 0;        // 0x17F, set once it transitions out; the face buttons are left alone then
};

void IngameView_HoldGarageHidden(IngameView* view, bool raise);                         // 0x825B29C8
void IngameView_HoldFullViewportHidden(IngameView* view, bool raise);                                       // 0x825B2AE8
void IngameView_ShowComponentInfo(ViewportLayoutStack* owner, Profile* player, const ComponentInfoParams* params); // 0x823B8C38
struct ComponentInfoSetting;
void IngameView_ShowComponentInfoForBlock(Profile* player, ComponentInfoCallback callback, void* data,
                                          const AssetId* block, int32_t listSettings, int32_t count,
                                          int32_t setting, const ComponentInfoSetting* settings,
                                          int32_t settingCount, ComponentColourCallback colour,
                                          ComponentFrameCallback frame); // 0x825545B8
void IngameView_HideComponentInfo(ViewportLayoutStack* owner, Profile* player); // 0x823B9308

// What IngameView_ShowMPTimer hands the multiplayer timer scene, 16 bytes on the Xbox.
struct MPTimerParams // 0x82553AC0
{
    float time;        // 0x00, the time
    const char* label; // 0x04, the label
    void (*onTimeUp)(Profile* player, void* data); // 0x08, ChallengeStartDisplay_c_OnTimeUp
    void* callbackData;         // 0x0C, its data
};
void IngameView_ShowMPTimer(Profile* player, float time, const char* label, void* data); // 0x82553AC0
void IngameView_CloseMPTimer(Profile* player);
UIScene* IngameView_GetLoadVehicleScene(ViewportLayoutStack* owner, Profile* player);                // 0x823B96E0
UIScene* IngameView_GetComponentInfoScene(ViewportLayoutStack* owner, Profile* player);              // 0x823B9F20
UIScene* IngameView_GetFullViewportScene(ViewportLayoutStack* owner, Profile* player);               // 0x823BA130
// 0x823B8970
void IngameView_ShowFullViewport(ViewportLayoutStack* owner, const void* sceneData, int32_t sceneIndex, Profile* player);
void IngameView_HideFullViewport(ViewportLayoutStack* owner, Profile* player);                                  // 0x823B8F38
int32_t IngameView_GetFullViewportSceneIndex(uint32_t index);                   // 0x825559A0
void IngameView_ShowFullViewportByIndex(Profile* player, uint32_t index, const void* sceneData); // 0x82555850
UIScene* IngameView_FindFullViewportScene(int32_t sceneIndex);                            // 0x82555940

class BlueprintPreview;
struct ChallengeGameRecord;

// The ChallengeStartDisplay_c scene, 384 bytes on the Xbox; offsets in comments are the Xbox's.
struct ChallengeStartDisplay : UIScene
{
    ChallengeStartDisplay();  // 0x825AC150
    ~ChallengeStartDisplay() override; // 0x825AC378
    int32_t OnInit(const void* data) override;                       // 0x825AC490
    void OnDestroy() override;                                              // 0x825AC718
    void Update(float frameTime) override;                               // 0x825AC780
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override;  // ChallengeStartDisplay_c_OnPressing
    void* OnNavigate(void* target, void* from) override;                   // ChallengeStartDisplay_c_FilterNavigation

    uint8_t unkB1[0xF];
    void* worldTitleText = nullptr;           // 0xC0, "WorldTitleText", online Multiplayer_Get's worldName
    void* gameTitleText = nullptr;            // 0xC4, "GameTitleText", online Multiplayer_Get's gameName
    void* styleTitleText = nullptr;           // 0xC8, "StyleTitleText": the record's styleKey, online the vehicle type
    void* bestTimeText = nullptr;             // 0xCC, "BestTimeText"
    void* bestTimeTitleText = nullptr;        // 0xD0, "BestTimeTitleText", shown and hidden with it
    void* objectivesSummaryText = nullptr;    // 0xD4, "ObjectivesSummaryText"
    void* selectedVehicleTitleText = nullptr; // 0xD8, "SelectedVehicleTitleText"
    void* vehicleNameText = nullptr;          // 0xDC, "VehicleNameText"
    void* previewTexture = nullptr;           // 0xE0, "vehiclePreview", the dynamic texture preview draws into
    void* objectivesButton = nullptr;         // 0xE4, "btnGameObjectives"
    void* chooseVehicleButton = nullptr;      // 0xE8, "btnChooseVehicle"
    void* createVehicleButton = nullptr;      // 0xEC, "btnCreateVehicle"
    void* startChallengeButton = nullptr;     // 0xF0, "btnStartChallenge"
    void* backButton = nullptr;               // 0xF4, "backButton"
    void* replayButton = nullptr;             // 0xF8, "replayButton"
    void* iconBackground = nullptr;           // 0xFC, "iconBG", hidden online
    void* notesIcon = nullptr;                // 0x100, "NotesIcon", lit once the player has the record's normal flag
    void* jiggyIcon = nullptr;                // 0x104, "JiggyIcon", likewise for the WorldChallenges_FindJiggyFlag flag
    void* trophyIcon = nullptr;               // 0x108, "TTIcon", likewise for the WorldChallenges_FindTrophyFlag flag
    void* ratingNotesIcon = nullptr;          // 0x10C, "RatingNotesIcon"
    void* ratingJiggyIcon = nullptr;          // 0x110, "RatingJiggyIcon"
    void* ratingTrophyIcon = nullptr;         // 0x114, "RatingTTIcon"
    BlueprintPreview* preview; // 0x118, the vehicle preview
    AssetId vehicle;           // 0x11C, the vehicle
    AssetId challenge;         // 0x120, the challenge
    int32_t previewCoverCount; // 0x124, raised by ChallengeStartDisplay_c_SetPreviewCovered while something covers the preview
    int32_t goesToGarage;      // 0x128, set once the create vehicle button heads for the garage
    int32_t isHidden = 0; // 0x12C, set once IngameView_HideChallengeStart hides it
    int32_t step;              // 0x130, the step ChallengeStartDisplay_c_SetStep set
    int32_t objectivesDialog;  // 0x134, the objectives dialog ChallengeStartDisplay_c_ShowObjectives queued
    int32_t vehicleDialog;     // 0x138, the dialog ChallengeStartDisplay_c_QueueIntroDialog queued
    int32_t startDialog;       // 0x13C, -1 for none; it, objectivesDialog or vehicleDialog keeps instructionDialog off
    int32_t instructionDialog; // 0x140, the instruction dialog ChallengeStartDisplay_c_FilterNavigation queued
    const ChallengeGameRecord* records; // 0x144, the challenge's game records
    int32_t awaitsTransition; // 0x148, set while the objectives wait on a transition
    int32_t sawLoading;       // 0x14C, set once that wait has seen the game loading
    uint8_t timerShown;       // 0x150, set once the multiplayer timer shows
    uint8_t albumSearched = 0; // 0x151, set once every replay album entry was looked at
    std::atomic<uint8_t> replayInfoLoaded = 0; // 0x152, set by ChallengeStartDisplay_c_OnReplayInfoLoaded
    int32_t bestReplay = -1;      // 0x154, the album entry with the best replay of the game, -1 for none
    int32_t bestReplayValue = -1; // 0x158, that replay's value
    int32_t albumEntry = 0;       // 0x15C, the album entry being looked at
    int32_t higherIsBetter;       // 0x160, the type 1 record's rankMode: 1 when a higher value is better
    AssetId gameAsset;            // 0x164, the level's gameId, the game's asset
    ReplayAlbumEntryInfo replayInfo; // 0x168, what the album last told about an entry
    float inputDelay; // 0x17C
};
UIScene* IngameView_GetChallengeStartScene(ViewportLayoutStack* owner, Profile* player); // 0x823B9790
void IngameView_ShowChallengeStart(Profile* player, const uint32_t* challenge, const uint32_t* vehicle,
                                   bool queuesDialog); // 0x82553448
// 0x82553560
void IngameView_HideChallengeStart(Profile* player, int32_t queuesDialog, int32_t respawn, int32_t endRound);
void IngameView_ShowLoadVehicle(Profile* player, LoadVehicleCallback callback, void* callbackData, uint32_t mode,
                                const uint32_t* firstVehicle, int32_t saveSize); // 0x82559D48
UIScene* IngameView_GetGarageScene(ViewportLayoutStack* owner, Profile* player);                  // 0x823B94D0
UIScene* IngameView_GetCrossHairScene(ViewportLayoutStack* owner, Profile* player);               // 0x823B9630
UIScene* IngameView_GetVehicleDialsScene(ViewportLayoutStack* owner, Profile* player);                      // 0x82256990
UIScene* IngameView_GetRewindDialScene(ViewportLayoutStack* owner, Profile* player);                       // 0x821C7E68
UIScene* IngameView_GetTimedScene(ViewportLayoutStack* owner, Profile* player);                // 0x823B9840
UIScene* IngameView_GetListMsgBoxScene(ViewportLayoutStack* owner, Profile* player);              // 0x823B9C60
UIScene* IngameView_GetGarageModeDisplayScene(ViewportLayoutStack* owner, Profile* player);       // 0x823B9E70
UIScene* IngameView_GetScene22(ViewportLayoutStack* owner, Profile* player);       // 0x823B9FD0
UIScene* IngameView_GetBanjoHealthIndicatorScene(ViewportLayoutStack* owner, Profile* player);    // 0x823BA080
UIScene* IngameView_GetInfoPointScene(ViewportLayoutStack* owner, Profile* player);               // 0x823BA1E0
UIScene* IngameView_GetMPTimerScene(ViewportLayoutStack* owner, Profile* player);                 // 0x823BA340
UIScene* IngameView_GetPreviewerScene(ViewportLayoutStack* owner, Profile* player);               // 0x823BA550
UIScene* IngameView_GetEditorDisplayScene(ViewportLayoutStack* owner, Profile* player);           // 0x823B9DC0
// Opens and closes the player's vehicle editor display, as VehicleEditor_SetMode does inline.
void IngameView_OpenEditorDisplay(Profile* player);
void IngameView_CloseEditorDisplay(Profile* player);

struct PitStopGarage;
void IngameView_ShowGarage(PitStopGarage* garage, int32_t sceneIndex, Profile* player); // 0x82555B48
void IngameView_HideGarage(Profile* player);                                         // 0x82555BF8
void IngameView_HideGarageModeDisplay(Profile* player);                              // 0x82555A68
void IngameView_SetGarageDisplayMode(PitStopGarage* garage, Profile* player, int32_t mode, int32_t lit,
                                      int32_t icons); // 0x82555AF0, sets the mode display
void IngameView_FocusGarage(Profile* player, int32_t refresh, int32_t timeline,
                                      int32_t lower); // 0x82555C80
void IngameView_UnfocusGarage(Profile* player, int32_t page, int32_t raise); // 0x82555DE8
void IngameView_ShowPreviewer(Profile* player);                                      // 0x82555FC8
void IngameView_HidePreviewer(Profile* player);                                      // 0x82556060
void IngameView_PreviewerSetBlockSize(Profile* player, const AssetId* block, int32_t show); // 0x825560E8
void IngameView_PreviewerSetPaintColour(Profile* player, int32_t show, uint32_t colour,
                                      const char16_t* text); // 0x82556148
void IngameView_PreviewerShowPartSize(Profile* player, int32_t show); // 0x825562A8
void IngameView_HideListMsgBox(ViewportLayoutStack* owner, Profile* player, int32_t destroy);             // 0x823B9168

// The list message box's answer: the button pressed (0 the first), the item picked or -1, and the player.
using ListMsgBoxCallback = int32_t (*)(void* context, int32_t button, int32_t index, Profile* player);
// Writes the item's text for the box's player; returns whether the item's enabled.
using ListMsgBoxItemText = int32_t (*)(void* context, int32_t index, Profile* player, char16_t* out,
                                       int32_t capacity);

// What a list message box is opened with, 0x1094 bytes on the Xbox; offsets in comments are the Xbox's.
struct ListMsgBoxParams
{
    char16_t text[2048];         // 0x00, the text
    ListMsgBoxCallback callback; // 0x1000
    void* context;               // 0x1004, the callbacks' context
    char buttonLabels[4][32];    // 0x1008, the label keys of its four buttons
    int32_t itemCount;           // 0x1088, the item count
    ListMsgBoxItemText itemText; // 0x108C
    int32_t firstItem;           // 0x1090
};

// Opens the list message box in the player's view; the button bar follows the labels given.
// The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowListMsgBox(Profile* player, const char16_t* text, const char* a, const char* b, const char* x,
                               const char* y, ListMsgBoxCallback callback, void* context, int32_t count,
                               ListMsgBoxItemText itemText); // 0x82558568
// Hides every button menu; then destroys the player's list message box, or has ViewportLayoutStack_Update close it.
void IngameView_CloseListMsgBox(Profile* player, int32_t destroy); // 0x825587D8
// The start menu's "cancel the game you have?" box, as scene 82 on its own; its scene id.
uint32_t StartMenu_AskOverwriteGame(Profile* player, const char16_t* text, void* menu); // 0x82558898
void ViewportLayoutStack_Update(ViewportLayoutStack* owner, float frameTime);                            // 0x8225DBB8
void IngameView_HideLoadVehicle(ViewportLayoutStack* owner, Profile* player); // 0x823B9200
void IngameView_CloseLoadVehicle(Profile* player);               // 0x82559EA8
