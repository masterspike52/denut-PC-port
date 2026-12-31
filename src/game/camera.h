#pragma once

#include <cstddef>
#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"

// Fields as Camera_Init (0x822BD740) writes them; the full size isn't known yet.
struct Camera
{
    Camera* previous;  // 0x00, the previous camera in its viewport's list
    Camera* next;      // 0x04, the next
    uint32_t priority; // 0x08
    uint32_t unk0C;
    Vec4 position; // 0x10, the position the audio listener uses
    Vec4 velocity; // 0x20
    Vec4 lookAt;   // 0x30
    Vec4 rotation; // 0x40, (0, 0, 0, 1) unless flag 1 is set
    float pitch;   // 0x50
    float yaw;     // 0x54
    float roll;    // 0x58
    uint32_t unk5C;
    float focalLength;   // 0x60, 23.054667 by default
    float nearPlane;     // 0x64, 0.01 by default
    float farPlane;      // 0x68, 100.0 by default
    uint32_t aspectMode; // 0x6C
    float depthOfField[5]; // 0x70, used while flags has 0x10: four values, then 0.8 from the cut cameras
    char name[33];
    uint8_t unkA5[3];
    uint32_t flags; // 0xA8
    float viewportAspect;  // 0xAC, the viewport's aspect ratio, from Viewport_ApplyAspect
    float projectionScale; // 0xB0, half the viewport height over tan(fov / 2), from Restart_Begin
    uint32_t viewportX; // 0xB4, viewportX to maxZ are a D3DViewport
    uint32_t viewportY; // 0xB8
    uint32_t width;  // 0xBC, the display's
    uint32_t height; // 0xC0
    float minZ;      // 0xC4
    float maxZ;      // 0xC8
};

// The Xbox offsets less position's, which moves with the pointer size.
static_assert(offsetof(Camera, aspectMode) - offsetof(Camera, position) == 0x6C - 0x10);
static_assert(offsetof(Camera, name) - offsetof(Camera, position) == 0x84 - 0x10);
static_assert(offsetof(Camera, flags) - offsetof(Camera, position) == 0xA8 - 0x10);
static_assert(offsetof(Camera, maxZ) - offsetof(Camera, position) == 0xC8 - 0x10);

constexpr uint32_t kCameraFlagUsesAngles = 1; // Camera_Init then zeroes pitch to roll and leaves rotation
constexpr uint32_t kCameraFlagDepthOfField = 0x10; // depthOfField holds values

struct App;
struct GameWorld;

// An entry of ViewportLayoutStack's stack; ViewportLayoutStack_SetLayout works on the top one.
struct ViewportLayoutEntry
{
    uint32_t sceneId;               // 0x00, the scene opened for the layout, or -1
    int32_t layout;                 // 0x04, the layout it was set up for
    uint32_t viewportCount;         // 0x08, how many of playerSlots are used
    uint32_t playerSlots[2];        // 0x0C, a local player slot per used viewport
    uint32_t appliedHold;           // 0x14, the hold ViewportLayoutStack_Update last gave every scene
    uint32_t wantedHold;            // 0x18, the hold wanted; once it differs each scene's hideCount changes
    uint32_t showsSecondButtonMenu; // 0x1C, set while the second full button menu is shown
    // 0x20, per slot; IngameView_ShowScoreTimeAward clears the player's. ViewportLayoutStack_Update keeps slots 0 and 1
    // whether it hides the score and time here, and at 0x28 (heldMenus[2 + slot]) whether it hides the face buttons.
    uint32_t heldMenus[4];     // 0x20
    float sceneCloseTimers[2]; // 0x30, per slot: the time until ViewportLayoutStack_Update closes scene 7, or -1 for none
    // 0x38, per slot; IngameView_HideMsgBox sets the player's when it keeps the message box. At 0x40
    // (closesMessageBox[2 + slot]) ViewportLayoutStack_Update closes the list message box.
    uint32_t closesMessageBox[4]; // 0x38
    GameWorld* world;             // 0x48, the world ViewportLayoutStack_PushWorld pushed it for; passed on to App_OpenScene
};

// What App::layoutStack points to: the app and a stack of entries.
struct ViewportLayoutStack
{
    App* app;            // 0x00
    InlineArray entries; // 0x04, ViewportLayoutEntry elements
};

// Inlined everywhere: the stack's top entry, or null when it's empty.
inline ViewportLayoutEntry* ViewportLayoutStack_GetTop(const ViewportLayoutStack* owner)
{
    const InlineArray& stack = owner->entries;
    return stack.end != stack.data ? reinterpret_cast<ViewportLayoutEntry*>(stack.end - stack.elementSize) : nullptr;
}

extern float g_cameraFov;            // 0x82E1B6B4, an angle in degrees
extern float g_viewportLodScales[2]; // 0x82E1B75C, one Camera_LodScaleSquared result per viewport
extern Vec4 g_viewportEyes[2];       // 0x82E1B770, each viewport camera's position

extern Camera g_mainCamera;  // 0x82E1B520
extern Camera* g_currentCamera; // set to g_mainCamera by CameraSystem_Init
extern int32_t g_displayAspectMode;
extern int32_t g_hasPixelProjection;
extern int32_t g_viewIsStale;
extern int32_t g_projectionIsStale;
extern int32_t dword_82E1B6C8;
extern int32_t g_viewportIsStale;
extern int32_t dword_82E1B6D0;
// A viewport's view override, 176 bytes on the Xbox; while isActive is set, projection stands in for
// g_projectionMatrix and view for g_viewMatrix.
struct ViewportView
{
    Matrix44 projection; // 0x00, the projection
    Matrix44 view;       // 0x40, the view
    Vec4 eye;            // 0x80, the eye, for the camera's position
    Vec4 forward;        // 0x90, read in place of g_cameraForward by FxElectricSpark_RenderInstance
    int32_t isActive; // 0xA0, CameraSystem_Init clears it
    uint8_t unkA4[0xC];
};
extern ViewportView g_viewportViews[2]; // one per viewport

struct D3DViewport;
extern D3DViewport g_currentViewport; // the viewport Viewport_ApplyAspect sets

// 0xA8 bytes: six points, then six planes as a normal and a distance; Frustum_FromCamera fills it.
struct Frustum
{
    float points[6][3]; // 0x00
    float planes[6][4]; // 0x48
};

extern Matrix44 g_viewMatrix;        // the view Restart_Begin builds
extern Matrix44 g_projectionMatrix;  // the projection Restart_Finish builds
extern Matrix44 g_inverseViewMatrix; // g_viewMatrix's inverse, which Frustum_FromCamera transforms by
extern Vec4 g_cameraForward;         // (0, 0, -1) turned by the camera's rotation, normalized
extern Frustum g_cameraFrustum;
extern Frustum g_viewportFrustums[2]; // per viewport, g_cameraFrustum for its camera as each world step began

// A link of the camera effect list; g_cameraEffects is its head, whose next is the first effect.
struct CameraEffectLink
{
    CameraEffectLink* previous; // 0x00, the previous link
    CameraEffectLink* next;     // 0x04, the next
};

// A camera shake, 0x90 bytes on the Xbox; CameraEffects_Update steps it by state and frees it once done.
struct CameraEffect : CameraEffectLink
{
    float nearDistance;      // 0x08, scaled by the actor when placed
    float farDistance;       // 0x0C, likewise
    Vec4 position;           // 0x10, its position, set with hasPosition
    float minFalloff;        // 0x20, the least its distance falloff goes to
    float duration;          // 0x24, how long state 4 runs, and the time state 3 counts down from
    float decay;             // 0x28, state 3's decay; 1 never ends it
    float amplitude;         // 0x2C, the amplitude
    float startOffset;       // 0x30
    float offset;            // 0x34, the current offset
    float offsetSign;        // 0x38, its sign, flipped every step
    float time;              // 0x3C, the time
    float curve[16];         // 0x40, state 4's curve: curveKeyCount {time, value} keys
    int32_t curveKeyCount;   // 0x80
    uint8_t state;           // 0x84, the state: 1 and 2 start 3 and 4
    uint8_t kind;            // 0x85, its kind
    uint8_t hasPosition;     // 0x86, set when position is
    uint8_t changesThisStep; // 0x87, state 3 only changes offset every other step
    uint8_t unk88[8];
};
CameraEffect* CameraEffects_Add(uint8_t kind); // 0x822BD5B0, a zeroed effect of the kind, first on the list
CameraEffect* CameraEffects_StartFromAsset(const uint32_t* id, const Vec4* position); // 0x822BD4D0, from an asset

void Camera_Init(Camera* camera, const char* name, uint32_t flags); // 0x822BD740
void CameraEffects_Update();                                       // 0x821B8B98
float SplitScreen_GetColumnCount(); // 0x822BC550, 2 when two viewports sit side by side, else 1
float SplitScreen_GetRowCount(); // 0x822BC5E0, 2 when two viewports are stacked, else 1
float Viewport_GetCameraAspect();   // 0x82208C50, the main camera's aspect mode, as a ratio per viewport
float Viewport_GetDisplayAspect();   // 0x822050D0, g_displayAspectMode's aspect mode, as a ratio per viewport
bool Viewport_FitAspectRect(D3DViewport* out, const D3DViewport* in, float aspect, float target); // 0x821E2C08
void Viewport_ApplyAspect();   // 0x822BC488
void Restart_Begin();          // 0x822BB8F0
void Restart_Finish();         // 0x822BC0E0
int32_t Viewport_ProjectToScreen(const float* point, float* out, int32_t* visible, int32_t useView, int32_t viewport,
                                 float boundX, float boundY, float offsetY, int32_t noOffset); // 0x823A8438
void Camera_FovFromFocalLength(int32_t mode, float* fov, float focalLength); // 0x821E4540, in degrees
float Camera_FocalLengthFromFov(int32_t mode, float fov); // port only: the other way, without the graphics options' share
void Frustum_FromCamera(float fov, float aspect, float nearZ, float farZ, const Matrix44* matrix,
                           Frustum* out); // 0x8221DE68
int32_t Frustum_TestBox(const Frustum* view, const Vec4* a, const Vec4* b); // 0x82A03D50
void Frustum_ExtractPlanesFromMatrix(const Matrix44* matrix, Frustum* out); // 0x821D8CF0, only the planes
void Frustum_FromViewProjection(const Matrix44& view, const Matrix44& projection,
                          Frustum* out); // 0x822091F8, plane distances negated
struct GameWorld;
bool Camera_MakeCurrent(GameWorld* world, int32_t viewport, Camera* camera, int32_t update); // 0x822BC8E8
bool Camera_FitDepthToWorld(GameWorld* world, int32_t viewport, Camera* camera); // 0x82248958
void World_GetDepthRange(const GameWorld* world, const Matrix44* view, float* nearZ,
                                 float* farZ); // 0x82249490
void CameraEffects_Apply(Vec4* position, float* angles); // 0x8226EE40, applies the camera effects
void CameraEffect_ApplyOffset(uint8_t kind, Vec4* position, float* angles, float amount); // 0x822BD650
void CameraSystem_Init();                                           // 0x822BB830
bool CameraList_SelectByName(uint32_t viewport, const char* name);  // 0x821F45B8
void CameraSystem_RemoveCamera(Camera* camera);                     // 0x822BC730
void CameraSystem_AddCamera(uint32_t viewport, Camera* camera, int32_t priority); // 0x822BC670
void Camera_SetRotation(Camera* camera, const Vec4* rotation);   // 0x821B8DF8
void Camera_LookAt(Camera* camera, const Vec4* target);   // 0x822BD840, turns it to face the point
void CameraSystem_LayoutSplitScreen();                              // 0x822BD358
void SplitScreen_Update();                                          // 0x8255BDD0
void Game_ProcessPendingReset(int32_t mode);                        // 0x822489E8
void CameraSystem_UpdateViewports();                                // 0x822DB248
bool CameraSystem_IsSplitScreen();                                  // 0x822BC848
bool Viewport_CopyCameraViewport(int32_t viewport, D3DViewport* out);   // 0x822BC888
bool Viewport_GetSplitScreenRect(uint32_t viewport, float* left, float* right, float* top,
                                 float* bottom); // 0x821D6CF0, in clip space
struct D3DRect;
struct D3DTexture;
void Viewport_GetSplitScreenPixelRect(uint32_t viewport, D3DRect* rect, D3DTexture* texture); // 0x821D7CA0
float Camera_LodScaleSquared(float angle, float height);            // 0x8225CF80
float Math_Tan(float x);                                // 0x821D66C8, tan through the CRT
ViewportLayoutEntry* ViewportLayoutStack_PushWorld(ViewportLayoutStack* owner, GameWorld* world);      // 0x823B8178
void ViewportLayoutStack_PopWorld(ViewportLayoutStack* owner, GameWorld* world);        // 0x823B8250
void ViewportLayoutStack_SetLayout(ViewportLayoutStack* owner, GameWorld* world, int32_t layout); // 0x823B85B8
int32_t ViewportLayoutEntry_SetUpSlots(ViewportLayoutStack* owner, ViewportLayoutEntry* entry, int32_t layout); // 0x823B8728
