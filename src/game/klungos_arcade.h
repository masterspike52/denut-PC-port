#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/klungos_dlc_game.h"

struct GameWorld;
struct EntitySceneControlBanjoXKlungosArcade;

// A vertex of an arcade sprite's quad, 20 bytes.
struct KlungosArcadeSpriteVertex
{
    float x, y, z;
    float u, v;
};

// An arcade sprite (vtable 0x82124424), 260 bytes on the Xbox: a textured quad around its pivot.
struct KlungosArcadeSprite
{
    KlungosArcadeSprite();                   // 0x8244C1C8
    KlungosArcadeSprite(D3DTexture* texture, D3DRect rect, KlungosArcadeSprite* parent); // 0x8244C2C0
    virtual const char* vf0() { return "Sprite"; } // 0x823C1458, shared with KlungosDLCSprite
    virtual void Update(float) {}   // 0x824E3AD0, does nothing
    virtual ~KlungosArcadeSprite(); // 0x8244CB48, its deleting form 0x8244C268

    Matrix44 transform;       // 0x10, the transform, rebuilt while transformChanged is set
    uint8_t transformChanged; // 0x50, set when the scale or position change
    uint8_t unk51[3];
    D3DTexture* texture;                   // 0x54, the texture
    KlungosArcadeSpriteVertex vertices[4]; // 0x58, the quad, around the pivot
    D3DRect textureRect;                   // 0xA8, the texture rect
    uint8_t isVisible;                     // 0xB8, set while drawn
    uint8_t isActive;                      // 0xB9, set while updated
    uint8_t unkBA[2];
    float rotationAngle;         // 0xBC, the rotation
    float scaleX;                // 0xC0, the x scale
    float scaleY;                // 0xC4, the y scale
    float x;                     // 0xC8, the x position
    float y;                     // 0xCC, the y position
    float pivotX;                // 0xD0, the pivot's x
    float pivotY;                // 0xD4, the pivot's y
    float colour[4];             // 0xD8, the colour
    KlungosArcadeSprite* parent; // 0xE8, the parent
    std::vector<KlungosArcadeSprite*> children; // 0xEC, the children
    KlungoPlace before; // port-only
};

// 0x8244C348
void KlungosArcadeSprite_Init(KlungosArcadeSprite* sprite, D3DTexture* texture, D3DRect rect, KlungosArcadeSprite* parent);
void KlungosArcadeSprite_RemoveChild(KlungosArcadeSprite* sprite, KlungosArcadeSprite* child); // 0x8244C668
const Matrix44* KlungosArcadeSprite_GetLocalMatrix(KlungosArcadeSprite* sprite);               // 0x8244C810
void KlungosArcadeSprite_UpdateTree(KlungosArcadeSprite* sprite, float frameTime);             // 0x8244CA50
// Sets the texture and its rect, rebuilding the quad around the pivot.
void KlungosArcadeSprite_SetTextureRect(KlungosArcadeSprite* sprite, D3DTexture* texture, D3DRect rect); // 0x8244C498
void KlungosArcadeSprite_SetPivot(KlungosArcadeSprite* sprite, const D3DXVector2* pivot);                // 0x8244C788

// The arcade's player (vtable 0x82123BC4), 368 bytes on the Xbox.
struct KlungosArcade_104 : KlungosArcadeSprite
{
    KlungosArcade_104(EntitySceneControlBanjoXKlungosArcade* arcade, float speed); // 0x82449158
    ~KlungosArcade_104() override = default; // its deleting form 0x824492E0

    EntitySceneControlBanjoXKlungosArcade* arcadeGame; // 0x110, the arcade
    uint8_t canCrash;          // 0x114, set while the machine can still crash
    float runSpeed;            // 0x118, the running speed
    int32_t runFrame;          // 0x11C, the running frame's rect, 3 to 6
    int32_t runFrameTicks;     // 0x120, frames on it
    int32_t ticksPerRunFrame;  // 0x124, frames per frame
    int32_t state;             // 0x128, its state: 6 once a level is won
    float halfWidth;           // 0x12C, the box's half width
    float halfHeight;          // 0x130, its half height
    float speedX;              // 0x134, the x speed
    float speedY;              // 0x138, the y speed, state 2 starts it at deathSpeedY
    float gravity;             // 0x13C, the gravity
    float deathSpeedY;         // 0x140, -4 from the constructor
    float jumpSpeed;           // 0x144, the jump speed
    float unk148;              // 0x148
    uint8_t canJump;           // 0x14C, set while it can jump
    int32_t walkFrame;         // 0x150, the credits walk's frame
    int32_t walkFrameTicks;    // 0x154, frames on it
    int32_t ticksPerWalkFrame; // 0x158, frames per walk frame
    int32_t walkFrameCount;    // 0x15C, the walk frames
    int32_t walkSpeed;         // 0x160, the walk's speed
};

// An arcade sprite (vtable 0x82123BB8), 368 bytes on the Xbox, that the last level resets.
struct KlungosArcade_108 : KlungosArcadeSprite
{
    explicit KlungosArcade_108(EntitySceneControlBanjoXKlungosArcade* arcade); // the arcade's constructor's own
    ~KlungosArcade_108() override; // its deleting form 0x82448B18

    EntitySceneControlBanjoXKlungosArcade* arcadeGame; // 0x110, the arcade
    int32_t state;                   // 0x114, 0 throwing its sprite, 1 falling, 2 down
    int32_t minThrowTicks;           // 0x118, the arcade's minThrowSeconds in frames
    int32_t maxThrowTicks;           // 0x11C, the arcade's maxThrowSeconds in frames
    int32_t throwDelay;              // 0x120, a random frame count from minThrowTicks up to maxThrowTicks
    int32_t throwTicks;              // 0x124, the frames counted up to it
    KlungosArcadeSprite* projectile; // 0x128, a sprite of its own
    float projectileSpeed;           // 0x12C, the arcade's, projectile's speed to the left
    int32_t projectileFrame;         // 0x130, projectile's frame
    int32_t projectileFrameTicks;    // 0x134, ticks on it
    int32_t ticksPerProjectileFrame; // 0x138, ticks per frame
    int32_t projectileFrameCount;    // 0x13C, its frames
    int32_t bossFrame;               // 0x140, the frame
    int32_t bossFrameTicks;          // 0x144, ticks on it
    int32_t ticksPerBossFrame;       // 0x148, ticks per frame
    int32_t bossFrameCount;          // 0x14C, the frames
    int32_t fallTicks;               // 0x150, the ticks since it started falling
    int32_t fallFrame;               // 0x154, the falling frame, up to 13
    int32_t turnStartTick;           // 0x158, the tick it starts turning over at
    int32_t playerResumeTick;        // 0x15C, the tick the player runs again at
    int32_t fallFramesStartTick;     // 0x160, the tick the falling frames start at
    float turnSpeed;                 // 0x164, the turning speed
    float turnAcceleration;          // 0x168, what that gains each tick
};

// An enemy standing on the level's floor (vtable 0x82123BAC), 352 bytes on the Xbox.
struct KlungosArcadeEnemy : KlungosArcadeSprite
{
    KlungosArcadeEnemy(EntitySceneControlBanjoXKlungosArcade* arcade, D3DXVector2 position, int32_t frame, D3DRect rect0,
                  D3DRect rect1, KlungosArcadeSprite* parent); // 0x82448900
    void Update(float frameTime) override;    // 0x82448AC0
    ~KlungosArcadeEnemy() override = default; // its deleting form 0x82448A68

    EntitySceneControlBanjoXKlungosArcade* arcadeGame; // 0x110, the arcade
    D3DRect frameRects[2]; // 0x114, the frames
    int32_t frameIndex;    // 0x134, the frame
    int32_t frameCount;    // 0x138, how many there are
    int32_t frameTicks;    // 0x13C, ticks on it
    int32_t ticksPerFrame; // 0x140, ticks per frame
    float startX;          // 0x144, where it started
    float startY;          // 0x148
    float halfWidth;       // 0x14C, the box's half width
    float halfHeight;      // 0x150, its half height
};

// Draws the arcade's sprites (vtable 0x82124430), 128 bytes on the Xbox.
struct KlungosArcade_C8
{
    explicit KlungosArcade_C8(D3DDevice* device); // the arcade's constructor's own
    virtual ~KlungosArcade_C8() = default;        // its deleting form 0x8244CCB0

    Matrix44 projection;                    // 0x10, screen pixels to clip space
    D3DDevice* renderDevice;                // 0x50
    uint32_t savedBlendEnable;              // 0x54, the saved blendEnable bit 31
    uint32_t savedSrcBlend;                 // 0x58, the saved blendModes bits 0 to 4
    uint32_t savedDestBlend;                // 0x5C, the saved blendModes bits 8 to 12
    uint32_t savedCullMode;                 // 0x60, the saved rasterMode bits 0 to 2
    uint32_t savedHalfPixelOffset;          // 0x64, the saved halfPixelOffset bit 0
    uint32_t savedMagFilter;                // 0x68, the saved sampler 0 mag filter
    D3DVertexShader* savedVertexShader;     // 0x6C, the saved vertex shader
    D3DPixelShader* savedPixelShader;       // 0x70, the saved pixel shader
    D3DVertexDeclaration* savedDeclaration; // 0x74, the saved declaration
};

// A level, 36 bytes on the Xbox, read from its text layout.
struct KlungosArcade_CC
{
    EntitySceneControlBanjoXKlungosArcade* arcadeGame; // 0x00, the arcade
    int32_t width;                  // 0x04, the width in pixels
    int32_t height;                 // 0x08, the height in pixels
    int32_t columnCount;            // 0x0C, the columns
    int32_t rowCount;               // 0x10, the rows
    int32_t tileWidth;              // 0x14, a tile's width
    int32_t tileHeight;             // 0x18, a tile's height
    uint8_t* tiles;                 // 0x1C, the tiles
    KlungosArcadeSprite* enemyRoot; // 0x20, the enemies' parent
};

// Resets it as the last level starts.
void Group82448B98(KlungosArcade_108* sprite); // 0x82448B98

// The Klungo's Arcade machine's game, 296 bytes on the Xbox. Offsets in comments are the Xbox's.
struct EntitySceneControlBanjoXKlungosArcade
{
    uint32_t menuMusic;         // 0x00, the menus' music
    uint32_t levelMusic;        // 0x04, the levels' and the credits' music
    uint32_t lastLevelMusic;    // 0x08, the last level's music
    uint32_t levelWonCue;       // 0x0C, played on jingleEmitter as a level is won
    uint32_t dyingCue;          // 0x10, the cue the player's state 2 plays
    uint32_t jumpCue;           // 0x14, the jump cue
    uint32_t throwCue;          // 0x18, the cue levelBoss's own sprite appears with
    uint32_t projectileHitCue;  // 0x1C, the cue for that hitting the player
    uint32_t projectileMissCue; // 0x20, the cue for it leaving the screen
    uint32_t bossTurnCue;       // 0x24, the cue levelBoss turns over with
    uint32_t selectionCue;      // 0x28, the cue a moved selection plays
    uint32_t pressCue;          // 0x2C, the cue a press plays
    uint32_t backCue;           // 0x30, the cue backing out plays
    const uint32_t* currentMusic;     // 0x34, the music playing, or null
    AudioEmitterHandle musicEmitter;  // 0x38, the music's
    AudioEmitterHandle jingleEmitter; // 0x44, dyingCue's
    GameWorld* world;                 // 0x50, its world, whose audioWorkspace the cues play on
    uint8_t playerSlot;               // 0x54, the player slot the splash screen was opened for
    uint8_t unk55[3];
    int32_t currentScreen;   // 0x58, where Common_util_8244AD20 last went
    int32_t requestedScreen; // 0x5C, the same
    int32_t crashOdds;       // 0x60, each tick has one chance in this many to crash
    float crashOddsScale;    // 0x64, what crashOdds is multiplied by after a crash
    int32_t levelNotes[5];   // 0x68, the notes each level awards
    int32_t lastUnlockedLevel; // 0x7C, the levels up to it are unlocked
    int32_t lastWonLevel;      // 0x80, the levels up to it are won; 4 once all five are
    int32_t currentLevel;      // 0x84, the level picked
    uint8_t canSkipCredits;    // 0x88, set once the credits were closed; they can then be skipped
    int32_t displayWidth;      // 0x8C, the front buffer's width
    int32_t displayHeight;     // 0x90, its height
    uint8_t isWidescreen;      // 0x94, clear for a 4:3 display, where the scenes are stretched across
    uint8_t unk95[3];
    int32_t screenWidth;         // 0x98, the screen's width, 320
    int32_t screenHeight;        // 0x9C, the screen's height, 240
    float scrollX;               // 0xA0, the scroll
    float scrollSpeed;           // 0xA4, its speed, 3
    float backgroundScroll;      // 0xA8, the background's scroll
    float backgroundScrollSpeed; // 0xAC, its speed, 1
    const D3DRect* spriteRects; // 0xB0, the sprites' texture rects
    D3DDevice* renderDevice;      // 0xB4
    KlungosArcadeSprite* cabinet; // 0xB8, the cabinet
    D3DTexture* gameTexture;      // 0xBC, the game's render texture
    D3DSurface* gameTarget;       // 0xC0, its render target
    D3DTexture* spriteSheet;      // 0xC4, the sprite sheet
    KlungosArcade_C8* renderer;          // 0xC8
    KlungosArcade_CC* levels[5];         // 0xCC, the levels
    KlungosArcadeSprite* tileSprites[4]; // 0xE0, a sprite per tile
    KlungosArcadeSprite* gameSprite;   // 0xF0, the render texture on screen
    KlungosArcadeSprite* crashOverlay; // 0xF4, shown over it once the machine crashed
    KlungosArcadeSprite* crashSprite;  // 0xF8, shown in it then
    float timeSinceCrash;              // 0xFC, the time since the crash
    float crashDialogDelay;            // 0x100, when its dialog queues
    KlungosArcade_104* player;    // 0x104, the player
    KlungosArcade_108* levelBoss; // 0x108, the sprite the last level resets
    KlungosArcadeSprite* background;  // 0x10C, the background
    uint8_t isDialogOpen; // 0x110, the won level's scene stays up while it's set
    uint8_t isPaused;     // 0x111, set while the game is paused
    uint8_t hasQuit;      // 0x112, set once the arcade is quit
    uint8_t unk113;
    float minThrowSeconds;   // 0x114, levelBoss's minThrowTicks in seconds
    float maxThrowSeconds;   // 0x118, levelBoss's maxThrowTicks in seconds
    float projectileSpeed;   // 0x11C, levelBoss's
    uint32_t levelWonDialog; // 0x120, the dialog a won level queues
    uint32_t crashDialog;    // 0x124, the dialog a crash queues
    // Port-only from here: the ticks, the buttons pressed since the last one, and the scrolls before it.
    KlungoTicks ticks;
    uint32_t pressedSinceTick;
    float scrollXBefore;
    float backgroundScrollBefore;
};

extern EntitySceneControlBanjoXKlungosArcade* g_klungosArcade; // the arcade being played

// Plays a cue on the arcade's world.
void EntitySceneControlBanjoXKlungosArcade_PlaySound(const EntitySceneControlBanjoXKlungosArcade* arcade,
                                                     const uint32_t* cue); // 0x8244A7A8
// Sets the player's state, placing it for the states 0, 2 and 5.
void EntitySceneControlBanjoXKlungosArcade_util(KlungosArcade_104* player, int32_t state); // 0x82449338
// Goes where a scene closed with: a menu, the credits, a level or out.
void Common_util_8244AD20(EntitySceneControlBanjoXKlungosArcade* arcade, int32_t result); // 0x8244AD20
// After a won level: the next level's menu, or the credits after the last.
void KlungosArcadeLevelWon_c_vf3_helper_8244AFC8(EntitySceneControlBanjoXKlungosArcade* arcade); // 0x8244AFC8
// Awards a newly won level: its dialog, its notes, the progress and the last level's achievement.
void KlungosArcadeLevelWon_c_vf6_helper(EntitySceneControlBanjoXKlungosArcade* arcade); // 0x8244B070
// The won level's dialog's callback: the scene can close.
void KlungosArcadeLevelWon_c_vf6_callback(void* dialog); // 0x8244AFB0

// The arcade's game (klungos_arcade_game.cpp).
void EntitySceneControlBanjoXKlungosArcade_util_8244CCF8(KlungosArcade_C8* renderer, int32_t width,
                                                         int32_t height);                       // 0x8244CCF8
void EntitySceneControlBanjoXKlungosArcade_BeginSpriteRender(KlungosArcade_C8* renderer);       // 0x8244CFF0
void EntitySceneControlBanjoXKlungosArcade_DrawSpriteTree(KlungosArcade_C8* renderer, KlungosArcadeSprite* sprite,
                                                          Matrix44 parent);                     // 0x8244D1A8
void EntitySceneControlBanjoXKlungosArcade_DrawSprite(KlungosArcade_C8* renderer, KlungosArcadeSprite* sprite,
                                                      Matrix44 parent);                         // 0x8244D540
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244D5C0(KlungosArcade_C8* renderer,
                                                                             KlungosArcadeSprite* sprite); // 0x8244D5C0
void EntitySceneControlBanjoXKlungosArcade_EndSpriteRender(KlungosArcade_C8* renderer);         // 0x8244D618
// 0x8244B748. Reads a level's text: X, T and F are tiles, a digit that many enemies on top of each other.
int32_t EntitySceneControlBanjoXKlungosArcade_ParseLevelLayout(KlungosArcade_CC* level, const char* layout);
void EntitySceneControlBanjoXKlungosArcade_DrawLevelTiles(KlungosArcade_CC* level, KlungosArcade_C8* renderer,
                                                          Matrix44 view);                       // 0x8244BA80
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244BD48(KlungosArcade_CC* level,
                                                                             float frameTime);  // 0x8244BD48
// Moves a box by velocity through the level's solid tiles, giving the move made and whether it landed or hit its head.
void EntitySceneControlBanjoXKlungosArcade_CollideWithTiles(const KlungosArcade_CC* level, D3DXVector2 position,
                                                            D3DXVector2 half, D3DXVector2 velocity,
                                                            D3DXVector2* moved, bool* floor,
                                                            bool* ceiling);                     // 0x8244BE28
// The last level's sprite, throwing its own at the player, then falling.
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82448D80(KlungosArcade_108* sprite); // 0x82448D80
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449010(KlungosArcade_108* sprite); // 0x82449010
// The player's credits walk, running, last level's stand, move and update.
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824494A8(KlungosArcade_104* player); // 0x824494A8
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824495A0(KlungosArcade_104* player); // 0x824495A0
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824499D0(KlungosArcade_104* player); // 0x824499D0
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449AC8(KlungosArcade_104* player); // 0x82449AC8
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449C70(KlungosArcade_104* player); // 0x82449C70
// Starts the music named once nothing plays, or lets it go on.
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244A800(
    EntitySceneControlBanjoXKlungosArcade* arcade);                                             // 0x8244A800
// Queues the crash's dialog.
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244B178(
    EntitySceneControlBanjoXKlungosArcade* arcade);                                             // 0x8244B178
void EntitySceneControlBanjoXKlungosArcade_OnDialogDone(void* dialog);                          // 0x8244AF28
struct EntitySceneControlBanjoXKlungosArcadeParams;
EntitySceneControlBanjoXKlungosArcade* EntitySceneControlBanjoXKlungosArcade_ConstructGame(
    EntitySceneControlBanjoXKlungosArcade* arcade, D3DTexture* sheet,
    const EntitySceneControlBanjoXKlungosArcadeParams* params);                                 // 0x82449E98
void EntitySceneControlBanjoXKlungosArcade_RenderGame(EntitySceneControlBanjoXKlungosArcade* arcade); // 0x8244A8B8
void EntitySceneControlBanjoXKlungosArcade_UpdateGame(EntitySceneControlBanjoXKlungosArcade* arcade,
                                                      float frameTime);                         // 0x8244B238
void EntitySceneControlBanjoXKlungosArcade_DestroyGame(EntitySceneControlBanjoXKlungosArcade* arcade); // 0x8244B520

// The KlungosArcadeSplashScreen_c scene (scene 38, vtable 0x82160278), 224 bytes on the Xbox.
struct KlungosArcadeSplashScreen : UIScene
{
    KlungosArcadeSplashScreen() : UIScene(38) {}
    ~KlungosArcadeSplashScreen() override;                // 0x825D4DF0, its deleting form 0x825D4DA0
    int32_t ProcessMessage(XuiMessage* message) override; // UIScene_ProcessMessage_wrapper
    int32_t OnInit(const void* data) override;            // 0x825D4E40, data is the arcade
    void vf6(float frameTime) override;                   // 0x825D5010

    uint8_t unkB1[0xF];
    EntitySceneControlBanjoXKlungosArcade* arcadeGame = nullptr; // 0xC0, the arcade
    int32_t nextScreen = 0;         // 0xC4, what it closed with, handed to Common_util_8244AD20
    void* titleText = nullptr;      // 0xC8, "titleText"
    void* copyrightText = nullptr;  // 0xCC, "copyrightText"
    void* pressStartText = nullptr; // 0xD0, "pressStartText"
};

// The KlungosArcadeMainMenu_c scene (scene 39, vtable 0x821601E0), 224 bytes on the Xbox.
struct KlungosArcadeMainMenu : UIScene
{
    KlungosArcadeMainMenu() : UIScene(39) {}
    ~KlungosArcadeMainMenu() override;                    // 0x825D4930, its deleting form 0x825D48E0
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825D4850
    int32_t OnInit(const void* data) override;            // 0x825D4980, data is the arcade
    void vf6(float frameTime) override;                   // 0x825D4C78
    int32_t vf13(void* source, int32_t unk, uint8_t user) override; // 0x825D4C10

    uint8_t unkB1[0xF];
    EntitySceneControlBanjoXKlungosArcade* arcadeGame = nullptr; // 0xC0, the arcade
    int32_t nextScreen = 0;        // 0xC4, what it closed with, handed to Common_util_8244AD20
    void* titleText = nullptr;     // 0xC8, "titleText"
    void* acceptText = nullptr;    // 0xCC, "acceptText"
    void* levelsButton = nullptr;  // 0xD0, "menuButton1"
    void* creditsButton = nullptr; // 0xD4, "menuButton2", enabled once every level is won
    void* quitButton = nullptr;    // 0xD8, "menuButton3"
    int32_t isClosing = 0;         // 0xDC, set once a button was pressed: the scene closes
};

// The KlungosArcadeLevelMenu_c scene (scene 40, vtable 0x821600C0), 272 bytes on the Xbox.
struct KlungosArcadeLevelMenu : UIScene
{
    KlungosArcadeLevelMenu() : UIScene(40) {}
    ~KlungosArcadeLevelMenu() override;                   // 0x825D3F50, its deleting form 0x825D3F00
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825D3E58
    int32_t OnInit(const void* data) override;            // 0x825D3FA0, data is the arcade
    void vf6(float frameTime) override;                   // 0x825D4410
    int32_t vf13(void* source, int32_t unk, uint8_t user) override; // 0x825D4368

    uint8_t unkB1[0xF];
    EntitySceneControlBanjoXKlungosArcade* arcadeGame = nullptr; // 0xC0, the arcade
    int32_t nextScreen = 0;        // 0xC4, what it closed with, handed to Common_util_8244AD20
    void* titleText = nullptr;     // 0xC8, "titleText"
    void* acceptText = nullptr;    // 0xCC, "acceptText"
    void* backText = nullptr;      // 0xD0, "backText"
    void* levelButtons[5] = {};    // 0xD4, "menuButton1" to "menuButton5"
    void* statusTexts[5] = {};     // 0xE8, "statusText1" to "statusText5"
    int32_t skipsSelectionCue = 0; // 0xFC, set to keep the next moved selection quiet
    int32_t isClosing = 0;         // 0x100, set once a level was picked or the menu was left: the scene closes
};

// The KlungosArcadeCredits_c scene (scene 41, vtable 0x8215FF88), 288 bytes on the Xbox.
struct KlungosArcadeCredits : UIScene
{
    KlungosArcadeCredits() : UIScene(41) {}
    ~KlungosArcadeCredits() override;                     // 0x825D3560, its deleting form 0x825D3510
    int32_t ProcessMessage(XuiMessage* message) override; // UIScene_ProcessMessage_wrapper
    int32_t OnInit(const void* data) override;            // 0x825D35C0, data is the arcade
    void vf6(float frameTime) override;                   // 0x825D37F8

    uint8_t unkB1[0xF];
    EntitySceneControlBanjoXKlungosArcade* arcadeGame = nullptr; // 0xC0, the arcade
    int32_t nextScreen = 0;        // 0xC4, what it closed with, handed to Common_util_8244AD20
    float scrollSpeed = 60.0f;     // 0xC8, how fast the credits scroll up
    void* creditsWindow = nullptr; // 0xCC, "CreditsWindow"
    void* creditsScroll = nullptr; // 0xD0, its "CreditsScroll"
    void* theEndText = nullptr;    // 0xD4, the end window's "theEndText"
    void* titleText = nullptr;     // 0xD8, the scroll's "titleText"
    void* creditsTexts[16] = {};   // 0xDC, the scroll's "creditsText1" to "creditsText16"
    void* theEndWindow = nullptr;  // 0x11C, the window's "TheEndWindow"
};

// The KlungosArcadeLevelWon_c scene (scene 42, vtable 0x82160150), 208 bytes on the Xbox.
struct KlungosArcadeLevelWon : UIScene
{
    KlungosArcadeLevelWon() : UIScene(42) {}
    ~KlungosArcadeLevelWon() override;                    // 0x825D45C8, its deleting form 0x825D4578
    int32_t ProcessMessage(XuiMessage* message) override; // UIScene_ProcessMessage_wrapper
    int32_t OnInit(const void* data) override;            // 0x825D4620, data is the arcade
    void vf6(float frameTime) override;                   // 0x825D4718

    uint8_t unkB1[0xF];
    EntitySceneControlBanjoXKlungosArcade* arcadeGame = nullptr; // 0xC0, the arcade
    uint8_t hasReportedWin = 0;     // 0xC4, set once it told the arcade the level was won
    uint8_t unkC5[3];
    void* congratulationsText = nullptr; // 0xC8, "congratulationsText"
};

// The KlungosArcadeGamePaused_c scene (scene 43, vtable 0x82160018), 208 bytes on the Xbox.
struct KlungosArcadeGamePaused : UIScene
{
    KlungosArcadeGamePaused() : UIScene(43) {}
    ~KlungosArcadeGamePaused() override;                  // 0x825D3B00, its deleting form 0x825D3AB0
    int32_t ProcessMessage(XuiMessage* message) override; // UIScene_ProcessMessage_wrapper
    int32_t OnInit(const void* data) override;            // 0x825D3B60, data is the arcade
    void vf6(float frameTime) override;                   // 0x825D3CA0

    uint8_t unkB1[0xF];
    EntitySceneControlBanjoXKlungosArcade* arcadeGame = nullptr; // 0xC0, the arcade
    uint8_t unkC4 = 0;      // 0xC4
    uint8_t canUnpause = 0; // 0xC5, set once a frame went by without a start press: the one that paused can't unpause
    uint8_t unkC6[2];
    void* pausedText1 = nullptr; // 0xC8, "pausedText1"
    void* pausedText2 = nullptr; // 0xCC, "pausedText2"
};

// The KlungosDLCSplashScreen_c scene (scene 44, vtable 0x8215D480), 224 bytes on the Xbox.
struct KlungosDLCSplashScreen : UIScene
{
    KlungosDLCSplashScreen() : UIScene(44) {}
    ~KlungosDLCSplashScreen() override;                   // 0x825C1C60, its deleting form 0x825C1C10
    int32_t ProcessMessage(XuiMessage* message) override; // UIScene_ProcessMessage_wrapper
    int32_t OnInit(const void* data) override;            // 0x825C1CB0, data is the machine
    void vf6(float frameTime) override;                   // 0x825C1E90

    uint8_t unkB1[0xF];
    KlungosDLC* dlcGame = nullptr; // 0xC0, the machine
    int32_t nextScreen = 0;         // 0xC4, what it closed with, handed to KlungosDLC_SetState
    void* titleText = nullptr;      // 0xC8, "titleText"
    void* copyrightText = nullptr;  // 0xCC, "copyrightText"
    void* pressStartText = nullptr; // 0xD0, "pressStartText"
};

// The KlungosDLCMainMenu_c scene (scene 45, vtable 0x8215D3D0), 224 bytes on the Xbox.
struct KlungosDLCMainMenu : UIScene
{
    KlungosDLCMainMenu() : UIScene(45) {}
    ~KlungosDLCMainMenu() override;                       // 0x825C16E8, its deleting form 0x825C1698
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825C1608
    int32_t OnInit(const void* data) override;            // 0x825C1738, data is the machine
    void vf6(float frameTime) override;                   // 0x825C19D0
    int32_t vf13(void* source, int32_t unk, uint8_t user) override; // 0x825D4C10, shared with KlungosArcadeMainMenu

    uint8_t unkB1[0xF];
    KlungosDLC* dlcGame = nullptr; // 0xC0, the machine
    int32_t nextScreen = 0;        // 0xC4, what it closed with, handed to KlungosDLC_SetState
    void* titleText = nullptr;     // 0xC8, "titleText"
    void* acceptText = nullptr;    // 0xCC, "acceptText"
    void* levelsButton = nullptr;  // 0xD0, "menuButton1"
    void* creditsButton = nullptr; // 0xD4, "menuButton2", enabled once every level is won
    void* quitButton = nullptr;    // 0xD8, "menuButton3"
    int32_t isClosing = 0;         // 0xDC, set once a button was pressed: the scene closes
};

// The KlungosDLCLevelMenu_c scene (scene 46, vtable 0x8215D250), 288 bytes on the Xbox.
struct KlungosDLCLevelMenu : UIScene
{
    KlungosDLCLevelMenu() : UIScene(46) {}
    ~KlungosDLCLevelMenu() override;                      // 0x825C0B78, its deleting form 0x825C0B28
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825C0B00
    int32_t OnInit(const void* data) override;            // 0x825C0BC8, data is the machine
    void vf6(float frameTime) override;                   // 0x825C1120
    int32_t vf13(void* source, int32_t unk, uint8_t user) override; // 0x825C0F98

    uint8_t unkB1[0xF];
    KlungosDLC* dlcGame = nullptr; // 0xC0, the machine
    int32_t nextScreen = 0;        // 0xC4, what it closed with, handed to KlungosDLC_SetState
    void* titleText = nullptr;     // 0xC8, "titleText"
    void* acceptText = nullptr;    // 0xCC, "acceptText"
    void* backText = nullptr;      // 0xD0, "backText"
    void* levelButtons[8] = {};    // 0xD4, "menuButton1" to "menuButton8"
    void* statusTexts[8] = {};     // 0xF4, "statusText1" to "statusText8"
    int32_t skipsSelectionCue = 0; // 0x114, set to keep the next moved selection quiet
    int32_t isClosing = 0;         // 0x118, set once a level was picked or the menu was left: the scene closes
};

// The KlungosDLCCredits_c scene (scene 47, vtable 0x8215D078), 320 bytes on the Xbox.
struct KlungosDLCCredits : UIScene
{
    KlungosDLCCredits();                                  // CreateInstance's, at 0x825BFE30
    ~KlungosDLCCredits() override;                        // 0x825BFF68, its deleting form 0x825BFF18
    int32_t ProcessMessage(XuiMessage* message) override; // UIScene_ProcessMessage_wrapper
    int32_t OnInit(const void* data) override;            // 0x825BFFD8, data is the machine
    void vf6(float frameTime) override;                   // 0x825C0298

    uint8_t unkB1[0xF];
    KlungosDLC* dlcGame = nullptr; // 0xC0, the machine
    int32_t nextScreen = 0;           // 0xC4, what it closed with, handed to KlungosDLC_SetState
    float scrollSpeed = 60.0f;        // 0xC8, how fast the credits scroll up
    void* creditsWindow = nullptr;    // 0xCC, "CreditsWindow"
    void* creditsScroll = nullptr;    // 0xD0, its "CreditsScroll"
    void* crashOverlay = nullptr;     // 0xD4, its "crashOverlay", shown at the end
    void* assertionOverlay = nullptr; // 0xD8, its "assertionOverlay", shown at the end
    void* theEndText = nullptr;       // 0xDC, the end window's "theEndText"
    void* titleText = nullptr;        // 0xE0, the scroll's "titleText"
    void* creditsTexts[16] = {};      // 0xE4, the scroll's "creditsText1" to "creditsText16"
    void* theEndWindow = nullptr;     // 0x124, the window's "TheEndWindow"
    float stepTime = 0.0f;            // 0x128, the time in the current step, which the Xbox counts in frames
    uint8_t unk12C[4];
    int32_t overlayFrames = 195;   // 0x130, the frames the overlays show before the dialog
    int32_t fadeDelayFrames = 30;  // 0x134, the frames after the dialog before everything fades
    int32_t closeDelayFrames = 30; // 0x138, and the frames after that before it closes
    int32_t creditsStep = 0;       // 0x13C, 0 scrolling, 1 the end, 2 the overlays, 3 the dialog, 4 and 5 closing
};

extern KlungosDLCCredits* g_klungosDLCCredits; // the credits scene while it's up

// The KlungosDLCLevelWon_c scene (scene 48, vtable 0x8215D300), 208 bytes on the Xbox.
struct KlungosDLCLevelWon : UIScene
{
    KlungosDLCLevelWon() : UIScene(48) {}
    ~KlungosDLCLevelWon() override;                       // 0x825C1380, its deleting form 0x825C1330
    int32_t ProcessMessage(XuiMessage* message) override; // UIScene_ProcessMessage_wrapper
    int32_t OnInit(const void* data) override;            // 0x825C13D8, data is the machine
    void vf6(float frameTime) override;                   // 0x825C14D0

    uint8_t unkB1[0xF];
    KlungosDLC* dlcGame = nullptr; // 0xC0, the machine
    uint8_t hasReportedWin = 0;     // 0xC4, set once it told the machine the level was won
    uint8_t unkC5[3];
    void* congratulationsText = nullptr; // 0xC8, "congratulationsText"
};

// The KlungosDLCGamePaused_c scene (scene 49, vtable 0x8215D138), 208 bytes on the Xbox.
struct KlungosDLCGamePaused : UIScene
{
    KlungosDLCGamePaused() : UIScene(49) {}
    ~KlungosDLCGamePaused() override;                     // 0x825C0790, its deleting form 0x825C0740
    int32_t ProcessMessage(XuiMessage* message) override; // UIScene_ProcessMessage_wrapper
    int32_t OnInit(const void* data) override;            // 0x825C07F0, data is the machine
    void vf6(float frameTime) override;                   // 0x825C0930

    uint8_t unkB1[0xF];
    KlungosDLC* dlcGame = nullptr; // 0xC0, the machine
    uint8_t unkC4 = 0;      // 0xC4
    uint8_t canUnpause = 0; // 0xC5, set once a frame went by without a start press: the one that paused can't unpause
    uint8_t unkC6[2];
    void* pausedText1 = nullptr; // 0xC8, "pausedText1"
    void* pausedText2 = nullptr; // 0xCC, "pausedText2"
};

// The Klungo scenes' ProcessMessage: a notify 2 is swallowed, the rest go to UIScene's.
int32_t UIScene_ProcessMessage_wrapper(UIScene* scene, XuiMessage* message); // 0x825C1BE8

int32_t KlungosArcadeSplashScreen_c_CreateInstance(void* object, void** instance); // 0x825D4D18
int32_t KlungosArcadeMainMenu_c_CreateInstance(void* object, void** instance);     // 0x825D47B8
int32_t KlungosArcadeLevelMenu_c_CreateInstance(void* object, void** instance);    // 0x825D3DA0
int32_t KlungosArcadeCredits_c_CreateInstance(void* object, void** instance);      // 0x825D3458
int32_t KlungosArcadeLevelWon_c_CreateInstance(void* object, void** instance);     // 0x825D44F8
int32_t KlungosArcadeGamePaused_c_CreateInstance(void* object, void** instance);   // 0x825D3A28
// Puts the credit texts' and the end's localized texts on them.
void KlungosArcadeCredits_c_SetLocalizedText(KlungosArcadeCredits* scene);       // 0x825D36D8
// Labels the level buttons, marking each won, not won or locked, and focuses the picked level.
void KlungosArcadeLevelMenu_c_SetupLevelButtons(KlungosArcadeLevelMenu* scene);  // 0x825D40B8
void KlungosArcadeMainMenu_c_SetLocalizedText(KlungosArcadeMainMenu* scene);     // 0x825D4A78
void KlungosArcadeSplashScreen_c_SetLocalizedText(KlungosArcadeSplashScreen* scene); // 0x825D4F00

int32_t KlungosDLCSplashScreen_c_CreateInstance(void* object, void** instance); // 0x825C1B60
int32_t KlungosDLCMainMenu_c_CreateInstance(void* object, void** instance);     // 0x825C1570
int32_t KlungosDLCLevelMenu_c_CreateInstance(void* object, void** instance);    // 0x825C0A38
int32_t KlungosDLCCredits_c_CreateInstance(void* object, void** instance);      // 0x825BFE30
int32_t KlungosDLCLevelWon_c_CreateInstance(void* object, void** instance);     // 0x825C12B0
int32_t KlungosDLCGamePaused_c_CreateInstance(void* object, void** instance);   // 0x825C06B8
void KlungosDLCCredits_c_LocalizeTexts(KlungosDLCCredits* scene);          // 0x825C0158
// The queued end dialog's callback: the credits go on to close.
void KlungosDLCCredits_c_vf6_callback(void* dialog);                       // 0x825C0280
// Marks each level button won, not won or locked, enabling the open ones.
void KlungosDLCLevelMenu_c_UpdateLevelButtons(KlungosDLCLevelMenu* scene); // 0x825C0CE0
// Labels the menu and its level buttons, then focuses the picked level.
void KlungosDLCLevelMenu_c_SetupTexts(KlungosDLCLevelMenu* scene);         // 0x825C0E00
// Dims every status but the newly focused open level's, playing the move cue.
int32_t KlungosDLCLevelMenu_c_vf1_helper(KlungosDLCLevelMenu* scene, void* source); // 0x825C1040
void KlungosDLCMainMenu_c_LocalizeTexts(KlungosDLCMainMenu* scene);         // 0x825C1830
void KlungosDLCSplashScreen_c_LocalizeTexts(KlungosDLCSplashScreen* scene); // 0x825C1D70
