#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/app.h"

struct ViewportLayoutStack;
struct Array;
struct Object;
struct Profile;
struct GameWorld;

// An icon of the scene IngameView_GetMapScene finds, 80 bytes on the Xbox.
struct MapIcon
{
    Vec4 position;           // 0x00, the position, for an icon without an object
    Object* object;          // 0x10, the object it marks
    void* image;             // 0x14, XUI image
    void* arrowImage;        // 0x18, XUI image
    uint32_t unk1C;          // 0x1C
    float halfWidth;         // 0x20, half its image's width
    float halfHeight;        // 0x24, and height
    float opacity;           // 0x28, the opacity shown in state 1
    int32_t state;           // 0x2C, the state: 0 hidden, 1 shown, 2 shown at a quarter
    uint32_t needsSpecOSpy;  // 0x30, while set the icon is clear unless the scene's specOSpyActive is set
    int32_t isUsed;          // 0x34, in use
    int32_t type;            // 0x38, the indicator type
    uint32_t onWholeMap;     // 0x3C, set to place it on the whole map rather than round the player
    uint32_t isAboveOrBelow; // 0x40, set while its arrowImage shows it above or below the player
    uint8_t unk44[0xC];
};

struct D3DSurface;
struct D3DTexture;
struct TextureAsset;
struct XuiMessage;
struct XUIElementPropVal;

constexpr int kStatusDialNameSize = 35;
constexpr int kStatusDialFrameCount = 9;
constexpr int kStatusDialTextureCount = 7; // as many handles as fit before the count on the Xbox

// The "XuiClass_StatusDial_c" control on "XuiControl" (vtable 0x8200172C), 356 bytes on the Xbox: up to six
// thresholds over which its needle sweeps in fifths. Offsets in comments are the Xbox's.
struct StatusDial
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    StatusDial();                                       // 0x823B46D8
    virtual int32_t ObjectProc(XuiMessage* message);    // UIScene's 0x823AF840, HandleMessage
    virtual int32_t HandleMessage(XuiMessage* message); // 0x823B4670
    virtual ~StatusDial();                              // 0x823B4828, its deleting form 0x823B47D8

    void* object = nullptr; // 0x04, its XUI object
    uint32_t unk08 = 0;
    uint32_t unk0C = 0;
    TextureAsset* needleTexture = nullptr; // 0x10, the needle's texture, when the type has one
    TextureAsset* dialTexture = nullptr;   // 0x14, the dial's two textures
    float needle = 0.0f;                   // 0x18, where the needle is, on its way to targetNeedle
    float previousNeedle = 0.0f;           // 0x1C, where it was the frame before
    float targetNeedle = 0.0f;             // 0x20, how far round the needle points
    int32_t band = -1;                     // 0x24, the band StatusDial_SetBandForValue picked
    int32_t shadesToBandEnd = 0;           // 0x28, set to shade from the needle to the end of the band
    int32_t easesNeedle = 1;               // 0x2C, set for a needle that eases to targetNeedle
    int32_t hasLowLevel = 0;               // 0x30, set when it has a low level
    int32_t showsEmpty = 0;                // 0x34, set when it shows being empty
    float lowLevel = 0.0f;                 // 0x38, the low level
    char16_t needleTextureName[kStatusDialNameSize] = {};    // 0x3C, the needle texture's XUI name
    char16_t compositeTextureName[kStatusDialNameSize] = {}; // 0x82, the drawn dial's XUI name
    float thresholds[6] = {};   // 0xC8, rising thresholds
    int32_t thresholdCount = 0; // 0xE0, how many of them are used
    char typeName[0x10] = {};   // 0xE4, its type's name
    void* textureHandles[kStatusDialTextureCount] = {}; // 0xF4, what XUI knows its textures by
    int32_t textureHandleCount = 0;         // 0x110, how many
    float width = 0.0f;                     // 0x114, the dial's width
    float height = 0.0f;                    // 0x118, its height
    float diagonal = 0.0f;                  // 0x11C, its diagonal
    D3DTexture* compositeTexture = nullptr; // 0x120, the drawn dial
    D3DSurface* compositeSurface = nullptr; // 0x124, what it's drawn on
    int32_t shownState = 3;                 // 0x128, the state its timeline shows; 3 for none yet
    int32_t state = 0;                      // 0x12C, its state: 0 normal, 1 low, 2 empty
    int32_t framesFound = 0;                // 0x130, set once frames was looked up
    int32_t frames[kStatusDialFrameCount] = {}; // 0x134, its visual's named frames
    float shownTime = 0.0f;                     // 0x158, the world time it has been shown
    int32_t pulses = 0; // 0x15C, set to pulse until the needle arrives; a vehicle sets it on its fuel dial
    const char16_t* dialType = nullptr; // 0x160, the "DialType" property's place; its setter keeps nothing here
};

constexpr int kSpeedoFrameCount = 7;

// The Map_c scene (vtable 0x820040D8), 14640 bytes on the Xbox: the map round the player with the indicator icons,
// and the ride's speedo. IngameView::sceneIds[19] names it; offsets in comments are the Xbox's.
struct MapScene : UIScene // 0x822289D8
{
    MapScene() : UIScene(12) {}
    ~MapScene() override;                      // 0x825C82C8, its deleting form 0x825C8278
    int32_t OnInit(const void* data) override; // 0x825C83B0
    void Update(float frameTime) override;        // 0x821E05B8
    void* SaveState() override;                     // 0x825C89E0

    uint8_t unkB1[0xF];
    Vec4 speedoCentre{}; // 0xC0, the speedo's centre: OnInit adds its half size to what the Xbox left here, zero here
    void* mapImage = nullptr;             // 0xD0, the "Map" image
    void* playerArrow = nullptr;          // 0xD4, the player's "Arrow"
    void* northMarker = nullptr;          // 0xD8, the "NorthMarker"
    void* speedoDial = nullptr;           // 0xDC, the "SpeedoDial"
    void* noSpeedoFrame = nullptr;        // 0xE0, the "NoSpeedoFrame"
    void* speedTarget = nullptr;          // 0xE4, "SpeedTarget", a speed objective's element, hidden by IngameView_HideSpeedTarget
    void* speedTargetAlternate = nullptr; // 0xE8, "SpeedTarget1", likewise
    void* policeActive = nullptr;         // 0xEC, "PoliceActive", hidden while g_isOnline is set
    void* policeBribed = nullptr;         // 0xF0, "PoliceBribed", likewise
    void* indicatorGroup = nullptr;       // 0xF4, "IndicatorGroup", the element the icons' images go in
    StatusDial* speedo;      // 0xF8, the speedo's dial
    void* mapTexture;        // 0xFC, the level's map texture asset
    void* mapTextureHandle;  // 0x100, what XUI knows it by
    void* upArrowHandle;     // 0x104, what XUI knows upArrowTexture by
    void* upArrowTexture;    // 0x108, the "mapup_arrow" texture asset
    void* downArrowHandle;   // 0x10C, what XUI knows downArrowTexture by
    void* downArrowTexture;  // 0x110, the "mapdown_arrow" texture asset
    void* levelArrowHandle;  // 0x114, what XUI knows levelArrowTexture by
    void* levelArrowTexture; // 0x118, the "mapno_arrow" texture asset
    float arrowOffset;       // 0x11C, how far left of an icon its arrow sits
    float arrowWidth;        // 0x120, the arrows' width before a quarter off
    float arrowHeight;       // 0x124, and height
    void* iconTextures[201] = {}; // 0x128, by indicator type: its icon texture asset
    void* iconTextureHandles[201]; // 0x44C, by type: what XUI knows that texture by
    uint32_t typeNeedsSpecOSpy[201]; // 0x770, by type: the icons' needsSpecOSpy
    int32_t mapTextureWidth;  // 0xA94, the map texture's width in pixels
    int32_t mapTextureHeight; // 0xA98, and height
    float fillScaleX;         // 0xA9C, the texture's scale over the map image, per world unit across
    float fillScaleZ;         // 0xAA0, and per unit deep
    float worldMinX;          // 0xAA4, the world's lowest x
    float worldMinZ;          // 0xAA8, and z
    float fillOffsetX;        // 0xAAC, the fill's offset across
    float fillOffsetY;        // 0xAB0, and down
    float worldWidth;         // 0xAB4, the world's width the map covers
    float worldDepth;         // 0xAB8, and depth
    float mapWidth;           // 0xABC, the map image's width
    float mapHeight;          // 0xAC0, and height
    float mapHalfWidth;       // 0xAC4, half its width
    float mapHalfHeight;      // 0xAC8, half its height
    float speedoWidth;        // 0xACC, the speedo's width
    float speedoHeight;       // 0xAD0, and height
    float centreX;   // 0xAD4, the speed needle's x; the map's centre for icons round the player
    float centreY;   // 0xAD8, and y
    float iconReach; // 0xADC, how far from the centre icons round the player go
    float targetSpeed = 0.0f;      // 0xAE0, the target speed MapScene_ShowSpeedTarget last showed; cleared by IngameView_HideSpeedTarget
    float targetBlinkTimer = 0.0f; // 0xAE4, the target's blink timer; MapScene_ShowSpeedTarget sets it to 0.3
    float wholeMapWidth;  // 0xAE8, the whole map's width in pixels
    float wholeMapHeight; // 0xAEC, and height
    int32_t usesHideReasons;     // 0xAF0, set by OnInit: Update then keeps hideCount up for each reason to hide
    int32_t hiddenByGame;        // 0xAF4, hidden while the world's group 1 holds it or a transition runs
    int32_t hiddenByPartyLink;   // 0xAF8, hidden while the party link is down
    int32_t hiddenWithoutAvatar; // 0xAFC, hidden while the player has no avatar
    int32_t isRiding;            // 0xB00, set while the player rides: the speedo shows
    int32_t targetBlinks = 0; // 0xB04, set while the target blinks; MapScene_ShowSpeedTarget clears it
    int32_t speedoFramesFound; // 0xB08, set once every speedo frame is found
    int32_t speedoFrames[kSpeedoFrameCount]; // 0xB0C, the speedo frames, as kSpeedoFrames names them
    int32_t specOSpyActive; // 0xB28
    int32_t speedoState;    // 0xB2C, the speedo: 0 out, 2 coming in, 1 in, 3 going out
    char16_t upArrowImage[256];    // 0xB30, the arrow image for an icon above the player
    char16_t downArrowImage[256];  // 0xD30, below
    char16_t levelArrowImage[256]; // 0xF30, level with
    MapIcon icons[64];         // 0x1130
    MapIcon pauseMapIcons[64]; // 0x2530, the pause map's icons
};

// What Map_c's SaveState saves, 12 bytes on the Xbox: only the scene index is set.
struct MapState
{
    int32_t sceneIndex; // 0x00
    uint8_t unk04[8];
};

class HologramEffect; // 0x820018F0, an indicator's hologram, in game/world_effects.h

// An indicator a set holds for one player, 80 bytes on the Xbox.
struct HudIndicatorEntry
{
    Object* object; // 0x00, the object it marks; null for a fixed position
    uint8_t unk04[0xC];
    Vec4 position;            // 0x10, the position, without an object
    int32_t type;             // 0x20, the indicator type
    int32_t showsIcon;        // 0x24, whether it shows an icon
    MapIcon* icon;            // 0x28, its icon
    uint32_t groups;          // 0x2C
    HologramEffect* hologram; // 0x30, its hologram
    int32_t isHidden;         // 0x34
    float arrowRange;         // 0x38, the camera distance it's drawn within; 0 for any
    float iconRange;          // 0x3C, the flat distance its icon shows within; 0 for any
    float health;             // 0x40, the object's health
    uint8_t unk44[0xC];
};

// The indicators of every player, one array each, and how they show.
struct HudIndicatorSet
{
    Array* entries[2]; // 0x00, HudIndicatorEntry, by player slot
    int32_t mode;      // 0x08, 0, 1 or 2
};

// An entry of the list indicator types load from, 104 bytes on the Xbox.
struct HudIndicatorDef
{
    char typeName[0x40];        // 0x00, a sceneIndicatorType_ name; an empty one ends the list
    AssetId iconTexture;        // 0x40
    AssetId arrowTexture;       // 0x44
    AssetId mapIconTexture;     // 0x48, goes to HudIndicators::mapIconTextures
    uint32_t unk4C;             // 0x4C
    uint32_t needsSpecOSpy;     // 0x50, goes to HudIndicators::typeNeedsSpecOSpy
    int32_t hasHologram;        // 0x54
    float arrowRange;           // 0x58
    float iconRange;            // 0x5C
    int32_t hologramRangeIndex; // 0x60
    int32_t showsHealth;        // 0x64
};

// A type's settings, loaded on first use; 32 bytes on the Xbox.
struct HudIndicatorType
{
    uint8_t isLoaded; // 0x00, loaded
    uint8_t unk01[3];
    void* iconTexture;          // 0x04, asset: the icon drawn beside the arrow
    void* arrowTexture;         // 0x08, asset: the type's own arrow texture
    uint32_t unk0C;             // 0x0C
    float arrowRange;           // 0x10
    float iconRange;            // 0x14
    int32_t hologramRangeIndex; // 0x18, picks one of HudIndicators::hologramRanges (1 to 3)
    uint8_t hasHologram;        // 0x1C
    uint8_t showsHealth;        // 0x1D, whether entries of the type keep their object's health; draws a health bar icon
    uint8_t unk1E[2];
};

// The level's indicators at 0x2750; offsets in comments are the Xbox's, from there.
struct HudIndicators
{
    GameWorld* world;            // 0x00, the world
    const uint8_t* asset;        // 0x04, an asset whose HudIndicatorDef list starts at 0x38
    Array* sets;                 // 0x08, HudIndicatorSet pointers
    HudIndicatorSet* levelSet;   // 0x0C, the set the level elements add to
    HudIndicatorType types[201]; // 0x10, by type
    struct D3DVertexShader* arrowShader; // 0x1930, the arrows' vertex shader
    void* defaultArrowTexture; // 0x1934, the arrow texture of types with only an iconTexture
    float unk1938;             // 0x1938
    float ownArrowSize;        // 0x193C, the size of a type's own arrow texture
    float offScreenArrowSize;  // 0x1940, the arrow's size off screen
    float onScreenArrowSize;   // 0x1944, and on screen
    float iconSize;            // 0x1948, the size of the type's icon beside the arrow
    float iconOffset;          // 0x194C, how far that icon sits from the arrow
    float hologramRanges[3];   // 0x1950, the hologram ranges
    uint8_t unk195C[4];
    uint8_t isShown;              // 0x1960, HudIndicators_DrawViewport draws the sets while set
    uint8_t unk1961[3];
    AssetId mapTexture;              // 0x1964, the map texture Map_c shows
    AssetId mapIconTextures[201];    // 0x1968, by type
    uint32_t typeNeedsSpecOSpy[201]; // 0x1C8C, by type
};

MapScene* IngameView_GetMapScene(ViewportLayoutStack* owner, Profile* player); // 0x822289D8
void HudIndicators_Init(HudIndicators* indicators, const AssetId* id, GameWorld* world); // 0x825122A8
void HudIndicators_LoadType(HudIndicators* indicators, int32_t type);  // 0x825136D8
void HudIndicators_Add(GameWorld* world, HudIndicatorSet* set, Profile* player, Object* object,
                       const Vec4* position, int32_t type, int32_t shown, uint32_t groups, const AssetId* model,
                       bool atFront); // 0x82512550
void HudIndicators_UpdateSet(HudIndicators* indicators, HudIndicatorSet* set); // 0x82512A38
HudIndicatorSet* HudIndicators_CreateSet(HudIndicators* indicators, int32_t mode);  // 0x825123E0
void HudIndicators_DestroySet(HudIndicators* indicators, HudIndicatorSet* set);     // 0x82512440
// Without an object, the indicators at the position go.
void HudIndicators_Remove(HudIndicatorSet* set, Profile* player, Object* object, const Vec4* position); // 0x82512898
void HudIndicators_RemoveGroups(HudIndicatorSet* set, uint32_t groups); // 0x821ED900
HudIndicatorEntry* HudIndicators_FindEntry(HudIndicatorSet* set, Profile* player, Object* object,
                                         const Vec4* position);                   // 0x821DB010
void HudIndicators_SetIconState(Profile* player, MapIcon* icon, int32_t state); // 0x821DB0D8
void MapScene_SetIconState(MapScene* scene, MapIcon* icon, int32_t state); // 0x825C8920
void MapScene_UpdateIconOpacity(MapScene* scene, MapIcon* icon);            // 0x825C8A20
// Turn the player's indicator for the object on or off, in the level elements' set or the entity's in each local
// player's; a null set takes the level's.
void HudIndicators_SetLevelIndicatorActive(HudIndicators* indicators, Profile* player, Object* object,
                                        const Vec4* position, int32_t active); // 0x825129C0
struct Entity;
// Marks the entity, or the position when given, for both local players; a null set is the level's current one.
int32_t HudIndicators_AddForLocalPlayers(Entity* entity, HudIndicatorSet* set, int32_t type,
                                         const Vec4* position); // 0x8253CEA8
void HudIndicators_SetActiveForLocalPlayers(Entity* entity, HudIndicatorSet* set, int32_t active); // 0x8253D040
void HudIndicators_ClearPlayer(HudIndicatorSet* set, uint32_t slot);              // 0x825137E8
void HudIndicators_DestroyMatching(MapScene* scene, Object* object, const Vec4* position); // 0x825C8880
void HudIndicators_DestroyIconAt(Profile* player, const Vec4* position);              // 0x8255A548
int32_t StatusDial_ValueToNeedle(const StatusDial* dial, float value, float* fraction); // 0x82256190
int32_t StatusDial_SetBandForValue(StatusDial* dial, float value, bool spread);          // 0x8225F050, the band
StatusDial* StatusDial_FromHandle(void* object);                                    // 0x821CE280
int32_t XuiClass_StatusDial_c_CreateInstance(void* object, void** instance);        // 0x823AF2E0
int32_t XuiClass_StatusDial_c_RegisterClass();                                      // 0x823AF1D0
// The "DialType" property's setter: takes the type's settings and textures from the "statusdials" asset.
int32_t StatusDial_SetDialType(uint32_t index, void* object, const XUIElementPropVal* value); // 0x823B4978
// Makes the texture's frames known to XUI by the name, numbered when there are several.
void StatusDial_RegisterNeedleTexture(StatusDial* dial, const TextureAsset* texture, const char16_t* name); // 0x823B4C98
int32_t StatusDial_PlayTimeline(StatusDial* dial, int32_t start, int32_t end, int32_t loop); // 0x823B4900
int32_t StatusDial_UpdateNeedle(StatusDial* dial);                                  // 0x821DF1A8
void StatusDial_ComposeTexture(StatusDial* dial);                              // 0x821FF250, draws its texture
extern void* g_statusDialBaseClass; // StatusDial_FromHandle's cached XuiControl class
extern void* g_statusDialClass;     // and XuiClass_StatusDial_c
void MapScene_ShowSpeedTarget(MapScene* scene, float speed);                      // 0x821CC780
struct PlayerCamera;
struct TextureRecord;
float PlayerCamera_GetYaw(const PlayerCamera* body); // 0x82233DE8, the yaw of its camera's rotation
// Places the icon on the map, whole or round the player, and its arrow by whether it's above or below the player.
void MapScene_PlaceIcon(MapScene* scene, MapIcon* icon); // 0x82233EF8
int32_t Map_c_CreateInstance(void* object, void** instance); // 0x825C81A8
// Moves and turns the "Map" image's fill so the point is at its centre and the angle faces up.
void Map_c_UpdateFillTransform(MapScene* scene, const float* position, float angle); // 0x8225B4E0
// Brings the speedo in or out as the player gets on or off a ride, once the frame playing has finished.
void SpeedoDial_PlayTransition(MapScene* scene, const char16_t* frame); // 0x821B3DA8
// Makes the texture's index'th D3D texture known to XUI by the name.
int32_t XuiTextureCache_AddTextureRecord(const TextureRecord* texture, const char16_t* name, void** handle,
                             int32_t index); // 0x8254B058
// Takes a free icon slot for the object, or for the position without one; null when none is free.
MapIcon* HudIndicator_CreateImage(MapScene* scene, Object* object, const Vec4* position,
                                              int32_t type); // 0x82244F58
