#pragma once

#include <cstdint>
#include <vector>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/display.h"
#include "game/klungo_ticks.h"
#include "game/worlds.h"

struct D3DDevice;
struct D3DTexture;
struct D3DSurface;
struct D3DVertexShader;
struct D3DPixelShader;
struct D3DVertexDeclaration;
struct Profile;

// D3DX's D3DXVECTOR2.
struct D3DXVector2
{
    float x;
    float y;
};

// One controller's two samples (14 bytes each on the Xbox): connected, then XINPUT_GAMEPAD from +2.
struct KlungosDLCPadSample
{
    uint8_t isConnected; // 0x00, set while XInputGetState succeeds
    uint8_t unk01;
    uint16_t buttons;     // 0x02, the buttons
    uint8_t leftTrigger;  // 0x04, the left trigger
    uint8_t rightTrigger; // 0x05, the right trigger
    int16_t leftStickX;   // 0x06, the left stick's x
    int16_t leftStickY;   // 0x08, the left stick's y
    int16_t rightStickX;  // 0x0A, the right stick's x
    int16_t rightStickY;  // 0x0C, the right stick's y
};

// 32 bytes on the Xbox.
struct KlungosDLCPad
{
    int32_t padIndex;                   // 0x00, the controller index
    KlungosDLCPadSample currentSample;  // 0x04, this frame's sample
    KlungosDLCPadSample previousSample; // 0x12, last frame's
    uint16_t pressedSinceTick;          // port-only, the buttons that went down since the last tick
};

// The DLC machine's base (vtable 0x821214C0): four controllers, read each frame.
struct KlungosDLCBase
{
    KlungosDLCBase();
    virtual void Update(float frameTime) = 0;
    virtual void vf1() = 0;
    virtual bool vf2() = 0;
    virtual ~KlungosDLCBase(); // 0x823C0EB8, its deleting form 0x823C0E00

    KlungosDLCPad* pads[4]; // 0x04
};

// A vertex as the sprites draw it: POSITION then TEXCOORD0, 24 bytes.
struct KlungosDLCSpriteVertex
{
    float x, y, z, w;
    float u, v;
};

// A 2D sprite (vtable 0x821214D8), 264 bytes on the Xbox: a textured quad with children drawn under its transform.
struct KlungosDLCSprite
{
    KlungosDLCSprite(D3DTexture* texture, D3DRect rect, KlungosDLCSprite* parent); // 0x823C0F70
    virtual const char* vf0();    // 0x823C1458, "Sprite"
    virtual void Update(float) {} // 0x824E3AD0, does nothing
    virtual ~KlungosDLCSprite();  // 0x823C1468, its deleting form 0x823C0F18

    Matrix44 transform;       // 0x04, the transform, rebuilt while transformChanged is set
    uint8_t transformChanged; // 0x44, set when rotationAngle to y change
    D3DTexture* texture;      // 0x48, the texture
    KlungosDLCSpriteVertex vertices[4]; // 0x4C, the quad, around the pivot
    D3DRect textureRect;      // 0xAC, the texture rect
    uint8_t isVisible;        // 0xBC, set while drawn
    uint8_t unkBD;            // 0xBD
    float rotationAngle;      // 0xC0, the rotation
    float scaleX;             // 0xC4, the x scale
    float scaleY;             // 0xC8, the y scale
    float x;                  // 0xCC, the x position
    float y;                  // 0xD0, the y position
    float pivotX;             // 0xD4, the pivot's x
    float pivotY;             // 0xD8, the pivot's y
    float colour[4];          // 0xDC, the colour (r, g, b, a)
    KlungosDLCSprite* parent; // 0xEC, the parent
    std::vector<KlungosDLCSprite*> children; // 0xF0, the children
    KlungoPlace before; // port-only
};

// 0x823C0FC8
void KlungosDLCSprite_Init(KlungosDLCSprite* sprite, D3DTexture* texture, D3DRect rect, KlungosDLCSprite* parent);
void KlungosDLCSprite_SetTexture(KlungosDLCSprite* sprite, D3DTexture* texture, D3DRect rect); // 0x823C10B0
void KlungosDLCSprite_SetPivot(KlungosDLCSprite* sprite, const D3DXVector2* pivot);            // 0x823C12A0
const Matrix44* KlungosDLCSprite_GetTransform(KlungosDLCSprite* sprite);                       // 0x823C1328

// Draws sprites with two compiled shaders (vtable 0x82121B48), 120 bytes on the Xbox.
struct KlungosDLCRenderer
{
    explicit KlungosDLCRenderer(D3DDevice* device); // 0x823C16F8
    virtual ~KlungosDLCRenderer();                  // 0x823C2658, its deleting form 0x823C18F0

    Matrix44 projection;                     // 0x04, screen pixels to clip space
    D3DDevice* renderDevice;                 // 0x44
    D3DVertexShader* vertexShader;           // 0x48
    D3DPixelShader* pixelShader;             // 0x4C
    D3DVertexDeclaration* vertexDeclaration; // 0x50
    uint32_t savedBlendEnable;               // 0x54, the saved blendEnable bit 31
    uint32_t savedSrcBlend;                  // 0x58, the saved blendModes bits 0 to 4
    uint32_t savedDestBlend;                 // 0x5C, the saved blendModes bits 8 to 12
    uint32_t savedCullMode;                  // 0x60, the saved rasterMode bits 0 to 2
    uint32_t savedHalfPixelOffset;           // 0x64, the saved halfPixelOffset bit 0
    uint32_t savedMagFilter;                 // 0x68, the saved sampler 0 mag filter
    D3DVertexShader* savedVertexShader;      // 0x6C, the saved vertex shader
    D3DPixelShader* savedPixelShader;        // 0x70, the saved pixel shader
    D3DVertexDeclaration* savedDeclaration;  // 0x74, the saved declaration
};

void KlungosDLCRenderer_SetScreenSize(KlungosDLCRenderer* renderer, int32_t width, int32_t height); // 0x823C1948
void KlungosDLCRenderer_SetRenderState(KlungosDLCRenderer* renderer);                              // 0x823C1AC8
// 0x823C1C68
void KlungosDLCRenderer_DrawSprite(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite, Matrix44 parent);
void KlungosDLCRenderer_DrawSpriteChildrenFirst(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite,
                                           Matrix44 parent);                              // 0x823C1F68
// 0x823C2268
void KlungosDLCRenderer_DrawSpriteWithMatrix(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite, Matrix44 parent);
// 0x823C22E8. Draws the sprite at its position rounded to whole pixels.
void Class82121B88_shared_823C22E8(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite, Matrix44 parent);
void Class82121B88_vf1_helper_823C23F0(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite); // 0x823C23F0
void Class82121B88_RestoreRenderState(KlungosDLCRenderer* renderer);                            // 0x823C2530

struct KlungosDLC;
struct KlungosDLCLevel;

// An enemy blob (vtable 0x82121B4C), 448 bytes on the Xbox; it falls along fallDirection and stacks on others.
struct KlungosDLCBlob : KlungosDLCSprite
{
    KlungosDLCBlob(KlungosDLC* dlc, D3DXVector2 position, D3DRect frame0, D3DRect frame1, D3DRect frame2,
                  D3DRect hit0, D3DRect hit1, D3DRect hit2, int32_t direction, int32_t kind); // 0x823C26A8
    void Update(float frameTime) override; // 0x823C2A40
    ~KlungosDLCBlob() override = default;  // its deleting form 0x823C29E8

    int32_t isShotproof;      // 0x108, nonzero for the kind shots don't kill
    int32_t hitFramesLeft;    // 0x10C, frames left showing the hit frames
    KlungosDLC* dlcGame;      // 0x110
    float unk114;             // 0x114
    float fallSpeed;          // 0x118, the fall speed
    float growSpeed;          // 0x11C, how fast it grows back to full size
    float gravity;            // 0x120, the gravity
    int32_t fallDirection;    // 0x124, the fall direction: 1 down, -1 up, 0 none
    D3DRect hitRects[3];      // 0x128, the hit frames
    D3DRect frameRects[3];    // 0x158, the frames
    int32_t frameSequence[6]; // 0x188, the frame sequence
    int32_t sequenceStep;     // 0x1A0, the step in it
    int32_t sequenceLength;   // 0x1A4, its length
    int32_t stepTicks;        // 0x1A8, frames on this step
    int32_t ticksPerStep;     // 0x1AC, frames per step
    uint8_t isFromBoss;       // 0x1B0, set for the boss's; the loops shift them
    float halfWidth;          // 0x1B4, the half width
    float halfHeight;         // 0x1B8, the half height
    uint8_t isUpsideDown;     // 0x1BC, set while drawn upside down
};

// The boss's health bar (vtable 0x82121B58), 288 bytes on the Xbox.
struct KlungosDLCHealthBar : KlungosDLCSprite
{
    explicit KlungosDLCHealthBar(KlungosDLC* dlc);
    ~KlungosDLCHealthBar() override; // 0x823C2D10 with its deleting form

    KlungosDLCSprite* fillSprite; // 0x108, the fill
    D3DRect fillRect;             // 0x10C, the fill's full rect
    float fillFraction;           // 0x11C, how much is filled
};

void Class82121B88_util_823C2D90(KlungosDLCHealthBar* bar, float fraction); // 0x823C2D90
int32_t Rand_IntRange(int32_t from, int32_t to);                            // 0x823C2E28

// The boss (vtable 0x82121B64), 444 bytes on the Xbox: it bobs ahead of the player and drops blobs.
struct KlungosDLCBoss : KlungosDLCSprite
{
    KlungosDLCBoss(KlungosDLC* dlc, D3DRect frame0, D3DRect frame1, D3DRect frame2); // 0x823C2E80
    void Update(float frameTime) override; // 0x823C3E70
    ~KlungosDLCBoss() override = default;  // its deleting form 0x823C3068

    int32_t defeatState; // 0x108, 0 alive, 1 spinning, 2 holding, 3 falling
    float fallSpeed;     // 0x10C, the fall speed
    float gravity;       // 0x110, the gravity
    float spinAngle;     // 0x114, the spin angle, then the hold's frames
    float spinSpeed;     // 0x118, the spin speed
    uint8_t unk11C[8];
    float opacity;            // 0x124, the alpha
    float fadeInSpeed;        // 0x128, how fast it fades in
    KlungosDLC* dlcGame;      // 0x12C
    int32_t hitsTaken;        // 0x130, the hits taken
    int32_t hitsToDefeat;     // 0x134, the hits it takes
    float bobLimits[2];       // 0x138, the bob's top and bottom
    float bobPhase;           // 0x140, the bob's phase
    float bobPhaseSpeed;      // 0x144, the phase speed
    float bobLimitSpeed;      // 0x148, how fast the top and bottom move to their targets
    int32_t dropDirection;    // 0x14C, which way its blobs fall
    int32_t dropKind;         // 0x150, which kind they are
    int32_t dropTiming;       // 0x154, the drop timing
    float targetBobLimits[2]; // 0x158, the targets for bobLimits
    int32_t framesSinceDrop;  // 0x160, frames since the last drop
    int32_t framesToNextDrop; // 0x164, frames to the next
    int32_t fewestDropFrames; // 0x168, the fewest
    int32_t mostDropFrames;   // 0x16C, the most
    int32_t dropCount;        // 0x170, the blobs dropped
    D3DRect frameRects[3];    // 0x174, the frames
    int32_t frameIndex;       // 0x1A4, the frame
    int32_t frameCount;       // 0x1A8, the frame count
    int32_t frameTicks;       // 0x1AC, frames on this one
    int32_t ticksPerFrame;    // 0x1B0, frames per frame
    float hitHalfWidth;       // 0x1B4, the hit box's half width
    float hitHalfHeight;      // 0x1B8, its half height
};

void KlungosDLCShip_util_823C30C0(KlungosDLCBoss* boss);                             // 0x823C30C0
void KlungosDLCBoss_vf1_helper(KlungosDLCBoss* boss);                                // 0x823C31A0
void KlungosDLCBoss_util_helper(KlungosDLCBoss* boss, int32_t timing);               // 0x823C3B30
void KlungosDLCBoss_ApplyTimelineEvents(KlungosDLCBoss* boss, float from, float to); // 0x823C3CD8

// A shot (vtable 0x82121B70), 272 bytes on the Xbox.
struct KlungosDLCShot : KlungosDLCSprite
{
    using KlungosDLCSprite::KlungosDLCSprite;
    void Update(float frameTime) override; // 0x823C4228
    ~KlungosDLCShot() override = default;  // its deleting form 0x823C41D0

    KlungosDLC* dlcGame; // 0x108
    float speed;         // 0x10C, the speed
};

// A blob's burst (vtable 0x82121B7C), 280 bytes on the Xbox: pieces flying out in a ring.
struct KlungosDLCBurst : KlungosDLCSprite
{
    KlungosDLCBurst(KlungosDLC* dlc, D3DXVector2 position, D3DRect rect); // 0x823C4248
    void Update(float frameTime) override; // 0x823C4420
    ~KlungosDLCBurst() override = default; // its deleting form 0x823C43C8

    KlungosDLC* dlcGame; // 0x108
    int32_t framesLeft;  // 0x10C, frames left
    int32_t pieceCount;  // 0x110, the pieces
    float pieceSpeed;    // 0x114, how far they move each frame
};

// A pickup (vtable 0x82121BA4), 272 bytes on the Xbox.
struct KlungosDLCPickup : KlungosDLCSprite
{
    KlungosDLCPickup(D3DTexture* texture, D3DRect rect, D3DXVector2 position, int32_t kind); // 0x823CBCC8
    ~KlungosDLCPickup() override = default; // its deleting form 0x823CBD80

    float averageSize;  // 0x108, half its rect's width and height together
    int32_t pickupKind; // 0x10C, the kind: 0, 1, 4 and 5 set the ship's mode, 2 and 3 its gravity, 6 the award
};

// The player's ship (vtable 0x82121B98), 388 bytes on the Xbox.
struct KlungosDLCShip : KlungosDLCSprite
{
    explicit KlungosDLCShip(KlungosDLC* dlc); // 0x823C6B88
    void Update(float frameTime) override;    // 0x823C8508
    ~KlungosDLCShip() override = default;     // its deleting form 0x823C6D30

    KlungosDLC* dlcGame;       // 0x108
    float flySpeed;            // 0x10C, the scroll speed
    int32_t firstFrame;        // 0x110, the first frame of its animation
    int32_t animationFrame;    // 0x114, the animation's frame (0 or 1)
    int32_t frameTicks;        // 0x118, frames on it
    int32_t ticksPerFrame;     // 0x11C, frames per frame
    int32_t halfFrameWidth;    // 0x120, half the first frame's width
    int32_t state;             // 0x124, its state: 14 once a level is won
    int32_t mode;              // 0x128, its mode: 0, 1 or 2
    float halfWidth;           // 0x12C, the box's half width
    float halfHeight;          // 0x130, its half height
    float speedX;              // 0x134, the x speed
    float speedY;              // 0x138, the y speed
    float gravity;             // 0x13C, the gravity
    float deathSpeedY;         // 0x140, the bounce when it dies
    float jumpSpeed;           // 0x144, the jump speed
    float stickSpeed;          // 0x148, mode 2's stick speed
    float unk14C;              // 0x14C
    uint8_t canJump;           // 0x150, set while it can jump
    int32_t loopIndex;         // 0x154, the level loop it's in, or -1
    int32_t loopBossHits;      // 0x158, the boss hits in this loop
    int32_t walkFrame;         // 0x15C, the credits walk's frame
    int32_t walkFrameTicks;    // 0x160, frames on it
    int32_t walkDelayTicks;    // 0x164, frames before the credits walk moves
    int32_t walkDelay;         // 0x168, that wait
    int32_t ticksPerWalkFrame; // 0x16C, frames per walk frame
    int32_t walkFrameCount;    // 0x170, the walk frames
    float walkSpeed;           // 0x174, the credits walk's speed
    int32_t gravityDirection;  // 0x178, the gravity's direction: 1 down, -1 up
    KlungosDLCSprite* pilot;   // 0x17C, the pilot
    int32_t pilotRectIndex;    // 0x180, the pilot's rect
};

void KlungosDLCShip_SetFrame(KlungosDLCShip* player, int32_t frame);         // 0x823C6D88
void KlungosDLCShip_util_helper(KlungosDLCShip* player, int32_t mode); // 0x823C6F58
void KlungosDLCShip_SetState(KlungosDLCShip* player, int32_t state);   // 0x823C6FE8
void KlungosDLCShip_vf1_helper(KlungosDLCShip* player);                // 0x823C7688
void KlungosDLCShip_vf1_helper_823C7770(KlungosDLCShip* player);       // 0x823C7770
void KlungosDLCShip_vf1_helper_823C7878(KlungosDLCShip* player);       // 0x823C7878
void KlungosDLCShip_vf1_helper_823C7EC8(KlungosDLCShip* player);       // 0x823C7EC8
void KlungosDLCShip_vf1_helper_823C7F90(KlungosDLCShip* player);       // 0x823C7F90
// Moves a box by velocity through the level's solid tiles, giving the move made and whether it landed or hit its head.
void KlungosDLCShip_vf1_helper_823CA1F0(const KlungosDLCLevel* level, D3DXVector2 position, D3DXVector2 half,
                                       D3DXVector2 velocity, D3DXVector2* moved, bool* floor,
                                       bool* ceiling); // 0x823CA1F0

// A level loop: between startX and endX the level repeats until the boss is hit bossHitsToLeave times.
struct KlungosDLCLevel_Loop
{
    float startX;            // 0x00
    float endX;              // 0x04
    int32_t bossHitsToLeave; // 0x08
};

// A boss event at x x, of kind eventKind with value setting.
struct KlungosDLCLevel_Event
{
    float x;           // 0x00
    int32_t eventKind; // 0x04
    int32_t setting;   // 0x08
};

// A level, 184 bytes on the Xbox, read from its tile map asset.
struct KlungosDLCLevel
{
    KlungosDLCLevel(KlungosDLC* dlc, const int32_t* data); // 0x823C86A8
    ~KlungosDLCLevel();                                    // 0x823CB390

    KlungosDLC* dlcGame;                           // 0x00
    std::vector<KlungosDLCLevel_Loop> loops;       // 0x04
    std::vector<KlungosDLCLevel_Event> bossEvents; // 0x1C
    std::vector<KlungosDLCSprite*> decorations;    // 0x34, the decorations
    int32_t startColumn;                           // 0x4C, the start's column
    int32_t startRow;                              // 0x50, its row
    int32_t width;                                 // 0x54, the width in pixels
    int32_t height;                                // 0x58, the height in pixels
    int32_t columnCount;                           // 0x5C, the columns
    int32_t rowCount;                              // 0x60, the rows
    int32_t tileWidth;                             // 0x64, a tile's width
    int32_t tileHeight;                            // 0x68, a tile's height
    uint8_t* tiles;                                // 0x6C, the tiles
    std::vector<KlungosDLCPickup*> pickups;        // 0x70, the pickups
    std::vector<KlungosDLCBlob*> blobs;            // 0x88, the blobs
    std::vector<KlungosDLCBurst*> bursts;          // 0xA0, the bursts
};

void KlungosDLCLevelWon_util_helper_823C8798(KlungosDLCLevel* level, const int32_t* data); // 0x823C8798
void Class82121B88_vf1_helper_823C9AF0(KlungosDLCLevel* level, Matrix44 view);              // 0x823C9AF0
// 0x823C9C20
void Class82121B88_vf1_helper_823C9C20(KlungosDLCLevel* level, KlungosDLCRenderer* renderer, Matrix44 view);
int32_t KlungosDLCLevel_GetTileAtPos(const KlungosDLCLevel* level, D3DXVector2 position);   // 0x823CA7C8
void Class82121B88_vf0_helper_823CA868(KlungosDLCLevel* level, float frameTime);           // 0x823CA868
void Class82121B88_vf0_helper_823CAF00(KlungosDLCLevel* level, float frameTime);           // 0x823CAF00
void Class82121B88_vf0_helper_823CB038(KlungosDLCLevel* level);                            // 0x823CB038

// The KlungosDLC machine's game (vtable 0x82121B88), 1064 bytes on the Xbox.
struct KlungosDLC : KlungosDLCBase
{
    KlungosDLC(D3DTexture* sheet, const AssetId* const* levels, const uint32_t* dialog0, const uint32_t* dialog1,
               const uint32_t* dialog2, const uint32_t* dialog3, const uint32_t* cues); // 0x823C47E0
    void Update(float frameTime) override; // 0x823C65C8
    void vf1() override;                   // 0x823C5740, draws the game
    bool vf2() override;                   // 0x823C4610
    ~KlungosDLC() override;                // 0x823C68A8, its deleting form 0x823C51A0

    uint32_t menuMusic;        // 0x14, the menus' music
    uint32_t levelMusic;       // 0x18, the game's and the credits' music
    uint32_t bossMusic;        // 0x1C, the music while the boss is in
    uint32_t levelWonCue;      // 0x20, played on jingleEmitter as a level is won
    uint32_t gameOverCue;      // 0x24, played on jingleEmitter as the ship dies
    uint32_t jumpCue;          // 0x28, the jump cue
    uint32_t shotCue;          // 0x2C, the shot cue
    uint32_t dyingCue;         // 0x30, the cue dying plays
    uint32_t pickupCue;        // 0x34, the gravity and mode 1 pickups' cue
    uint32_t normalModeCue;    // 0x38, the cue going back to mode 0 plays
    uint32_t startCue;         // 0x3C, the splash screen's start cue, and the mode 2 pickup's
    uint32_t bossDropCue;      // 0x40, the boss's drop cue
    uint32_t bossHitCue;       // 0x44, the boss's hit cue
    uint32_t bossDefeatedCue;  // 0x48, the boss's defeat cue
    uint32_t bossFallCue;      // 0x4C, the boss's fall cue
    uint32_t blobHitCue;       // 0x50, a shot hitting a hard blob
    uint32_t blobBurstCue;     // 0x54, a blob bursting
    uint32_t disabledPressCue; // 0x58, the cue a press on a disabled button plays
    uint32_t selectionCue;     // 0x5C, the cue a moved selection plays
    uint32_t pressCue;         // 0x60, the cue a press plays, and pausing
    uint32_t backCue;          // 0x64, the cue backing out plays
    const uint32_t* currentMusic; // 0x68, the music playing: menuMusic, levelMusic, bossMusic or none
    uint8_t unk6C;                // 0x6C
    uint8_t haveCreditsEnded;     // 0x6D, set as the credits end
    AudioEmitterHandle musicEmitter;  // 0x70, the music
    AudioEmitterHandle jingleEmitter; // 0x7C, the level won and game over sounds
    GameWorld* world;                 // 0x88, its world, whose audioWorkspace the cues play on
    uint8_t playerSlot;               // 0x8C, the player slot the splash screen was opened for
    int32_t currentScreen;            // 0x90, its state
    int32_t requestedScreen;          // 0x94, the state to go to
    int32_t openLevelCount;           // 0x98, the levels open; all but the last of them are won, and 9 is all eight
    uint8_t canSkipCredits;           // 0x9C, set once the credits were closed; they can then be skipped
    int32_t currentLevel;             // 0xA0, the level picked
    int32_t displayWidth;             // 0xA4, the front buffer's width
    int32_t displayHeight;            // 0xA8, its height
    uint8_t isWidescreen;             // 0xAC, clear for a 4:3 display, where the scenes are stretched across
    int32_t screenWidth;              // 0xB0, the game's width: 320
    int32_t screenHeight;             // 0xB4, its height: 240
    float scrollX;                    // 0xB8, the scroll
    float nearBackgroundScroll;       // 0xBC, the near background's
    float farBackgroundScroll;        // 0xC0, the far background's
    const D3DRect* spriteRects;       // 0xC4, the sheet's rects
    D3DDevice* renderDevice;          // 0xC8
    KlungosDLCSprite* cabinet;        // 0xCC, the cabinet
    KlungosDLCSprite* menuBackdrop;   // 0xD0, the menus' backdrop
    D3DTexture* gameTexture;          // 0xD4, the game's render texture
    D3DSurface* gameTarget;           // 0xD8, its render target
    D3DTexture* spriteSheet;          // 0xDC, the sprite sheet
    KlungosDLCRenderer* renderer;     // 0xE0
    uint8_t unkE4;                    // 0xE4
    KlungosDLCLevel* loadedLevel;     // 0x1E8
    KlungosDLCSprite* tileSprites[80]; // 0x1EC, a sprite per tile
    KlungosDLCSprite* gameSprite; // 0x32C, the render texture on screen
    KlungosDLCShip* ship;         // 0x330, the player
    std::vector<KlungosDLCShot*> shots; // 0x334, the shots
    KlungosDLCBoss* levelBoss;             // 0x34C, the boss
    KlungosDLCHealthBar* healthBar;        // 0x350, its health bar
    uint32_t maxShots;                     // 0x354, the shots that can be out at once
    KlungosDLCSprite* backgroundLayers[3]; // 0x358, the background layers
    float backgroundColours[8][4];         // 0x364, each level's background colour
    const float* backgroundColour;         // 0x3E4, the level's
    uint8_t isDialogOpen;                  // 0x3E8, the won level's scene stays up while it's set
    uint8_t isPaused;                      // 0x3E9, set while the game is paused
    uint8_t hasQuit;                       // 0x3EA, set once it's quit
    uint32_t gameWonDialog;                // 0x3F8, the dialog winning the last level queues
    uint32_t levelWonDialog;               // 0x3FC, the one winning any other queues
    uint32_t creditsDialog;                // 0x400, the dialog the credits queue
    uint32_t unk404;                       // 0x404
    AssetId levelAssets[8];                // 0x408, the levels
    // Port-only from here: the ticks, and the scrolls before the last one.
    KlungoTicks ticks;
    float scrollXBefore = 0.0f;
    float nearBackgroundScrollBefore = 0.0f;
    float farBackgroundScrollBefore = 0.0f;
};

extern KlungosDLC* g_klungosDLC; // the machine being played

void Class82121B88_UpdatePadStates(KlungosDLCBase* pads);  // 0x823C0E58
void KlungosDLC_LoadLevel(KlungosDLC* dlc, int32_t level); // 0x823C4618
void KlungosDLC_PlaySoundCue(const KlungosDLC* dlc, const uint32_t* cue); // 0x823C51F8
void Class82121B88_util_823C5250(KlungosDLC* dlc, const uint32_t* music); // 0x823C5250
void Class82121B88_vf0_helper_823C52A8(KlungosDLC* dlc);                // 0x823C52A8
void Class82121B88_vf0_helper_823C53A8(KlungosDLC* dlc, float frameTime); // 0x823C53A8
void KlungosDLC_SetState(KlungosDLC* dlc, int32_t state);               // 0x823C6238
// The won dialog's callback: the won level's scene can close.
void KlungosDLCLevelWon_c_vf6_callback(void* dialog);                   // 0x823C63E8
void KlungosDLC_AdvanceToNextLevel(KlungosDLC* dlc);                    // 0x823C6400
void KlungosDLCLevelWon_c_AwardLevelProgress(KlungosDLC* dlc);          // 0x823C64C0
