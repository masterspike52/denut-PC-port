#include "game/klungos_dlc_game.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/achievements.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/game_globals.h"
#include "game/global_shaders.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/session.h"
#include "game/ui.h"
#include "libraries/d3d.h"
#include "platform/platform.h"

namespace
{
constexpr float kHalfPi = 1.5707964f;
constexpr float kTwoPi = 6.2831855f;
constexpr uint8_t kSharedSlot = 255;
constexpr uint16_t kButtonStart = 0x10;
constexpr uint16_t kButtonA = 0x1000;
constexpr uint16_t kButtonX = 0x4000;
constexpr uint8_t kStorageBoxUp = 1; // g_storageBoxState while the storage device box is up
constexpr uint32_t kRenderFormat = 0x18280186;
constexpr int32_t kRenderWidth = 512;
constexpr int32_t kRenderHeight = 256;
constexpr int32_t kLayerWidth = 640;
constexpr int32_t kTileSprites = 80;
constexpr int32_t kLevels = 8;
constexpr uint32_t kFirstLevelFlag = 1415; // one flag per open level, nine in all
constexpr int32_t kLevelFlags = 9;
constexpr uint32_t kFlagFirstOpen = 0x587;
constexpr uint32_t kFlagAllWon = 0x58F;
constexpr uint32_t kFlagAwardFound = 0x590;
constexpr uint32_t kAchievementAllWon = 0x36;
constexpr uint32_t kAchievementAward = 0x3A;

// The scenes IngameView_ShowFullViewport opens.
enum : int32_t
{
    kSceneSplash = 44,
    kSceneMainMenu = 45,
    kSceneLevelMenu = 46,
    kSceneCredits = 47,
    kSceneLevelWon = 48,
    kScenePaused = 49,
};

// The machine's states (KlungosDLC::currentScreen).
enum : int32_t
{
    kDlcQuit = 1,
    kDlcSplash = 2,
    kDlcMainMenu = 3,
    kDlcLevelMenu = 4,
    kDlcCredits = 5,
    kDlcPlaying = 6,
};

// The ship's states (KlungosDLCShip::state).
enum : int32_t
{
    kShipIdle = 0,
    kShipStarting = 1,
    kShipFlying = 2,
    kShipDying = 3,
    kShipWinning = 4,
    kShipCreditsJump = 5,
    kShipWalkFirst = 6,
    kShipWalkLast = 12,
    kShipCreditsEnd = 13,
    kShipWon = 14,
    kShipDead = 15,
    kShipOverlays = 16,
};

// The sheet's rects (the 118 at 0x82DA29E0).
constexpr D3DRect kDlcSpriteRects[] = {
    {0, 0, 32, 32},       {32, 0, 64, 32},      {64, 0, 96, 32},      {96, 0, 128, 32},
    {128, 0, 160, 32},    {160, 0, 192, 32},    {192, 0, 224, 32},    {224, 0, 256, 32},
    {256, 0, 288, 32},    {288, 0, 320, 32},    {320, 0, 352, 32},    {352, 0, 384, 32},
    {384, 0, 416, 32},    {416, 0, 448, 32},    {448, 0, 480, 32},    {480, 0, 512, 32},
    {512, 0, 544, 32},    {544, 26, 576, 32},   {576, 0, 608, 6},     {608, 0, 640, 32},
    {640, 0, 672, 32},    {672, 0, 704, 32},    {704, 0, 736, 32},    {736, 0, 768, 32},
    {0, 32, 32, 64},      {32, 32, 64, 64},     {64, 32, 96, 64},     {96, 32, 128, 64},
    {128, 32, 160, 64},   {160, 32, 192, 64},   {192, 32, 224, 64},   {224, 32, 256, 64},
    {256, 32, 288, 64},   {288, 32, 320, 64},   {320, 32, 352, 64},   {352, 32, 384, 64},
    {384, 32, 416, 64},   {416, 32, 448, 64},   {448, 32, 480, 64},   {480, 32, 512, 64},
    {512, 32, 544, 64},   {544, 26, 576, 64},   {576, 32, 608, 6},    {608, 32, 640, 64},
    {640, 32, 672, 64},   {672, 32, 704, 64},   {704, 32, 736, 64},   {736, 32, 768, 64},
    {0, 64, 32, 96},      {32, 64, 64, 96},     {64, 64, 96, 96},     {96, 64, 128, 96},
    {128, 64, 160, 96},   {160, 64, 192, 96},   {192, 64, 224, 96},   {224, 64, 256, 96},
    {256, 64, 288, 96},   {288, 64, 320, 96},   {320, 64, 352, 96},   {352, 64, 384, 96},
    {384, 64, 416, 96},   {416, 64, 448, 96},   {448, 64, 480, 96},   {480, 64, 512, 96},
    {512, 64, 544, 96},   {544, 64, 576, 96},   {576, 64, 608, 6},    {608, 64, 640, 96},
    {640, 64, 672, 96},   {672, 64, 704, 96},   {704, 64, 736, 96},   {736, 64, 768, 96},
    {0, 96, 32, 128},     {32, 96, 64, 128},    {64, 96, 96, 128},    {96, 96, 128, 128},
    {128, 96, 160, 128},  {160, 96, 192, 128},  {192, 96, 224, 128},  {224, 96, 256, 128},
    {544, 320, 640, 384}, {640, 320, 736, 384}, {640, 384, 736, 448}, {438, 384, 490, 416},
    {502, 384, 554, 416}, {566, 384, 618, 416}, {438, 416, 490, 448}, {502, 416, 554, 448},
    {566, 416, 618, 448}, {448, 480, 480, 512}, {480, 480, 512, 512}, {438, 448, 490, 480},
    {502, 448, 554, 480}, {566, 480, 618, 512}, {224, 256, 288, 262}, {224, 264, 288, 270},
    {382, 366, 395, 370}, {416, 416, 420, 420}, {214, 300, 254, 364}, {254, 300, 294, 364},
    {294, 296, 334, 364}, {334, 296, 374, 364}, {382, 296, 440, 354}, {441, 296, 499, 354},
    {0, 378, 32, 442},    {320, 256, 352, 288}, {352, 256, 384, 288}, {384, 256, 416, 288},
    {416, 256, 448, 288}, {448, 256, 480, 288}, {480, 256, 512, 288}, {512, 256, 544, 288},
    {544, 256, 576, 288}, {0, 480, 320, 720},   {0, 736, 640, 976},   {704, 736, 1344, 976},
    {1408, 736, 2048, 976}, {768, 0, 2048, 720},
};

// The sheet rects the game names.
enum : int32_t
{
    kRectBoss = 80,
    kRectBossHit = 81,
    kRectBossDown = 82,
    kRectBlobFirst = 83, // three frames of a still blob, then three of the other kind
    kRectBlobOther = 86,
    kRectBlobDown = 89,
    kRectBlobUp = 90,
    kRectBlobHit = 91,
    kRectBar = 94,
    kRectBarFill = 95,
    kRectShot = 96,
    kRectBurst = 97,
    kRectShip = 98,
    kRectWalk = 104,
    kRectPilot = 105, // one per level
    kRectPilotCheer = 111,
    kRectPilotUpsideDown = 112,
    kRectMenus = 113,
    kRectLayer = 114,
    kRectCabinet = 117,
};

// " float4x4 matWVP : register(c0); ..." at 0x82121740.
constexpr char kVertexShaderSource[] =
    " float4x4 matWVP : register(c0);              "
    "                                              "
    " struct VS_IN                                 "
    "                                              "
    " {                                            "
    "     float4 ObjPos   : POSITION;              "
    "     float2 TexCoord : TEXCOORD0;             "
    " };                                           "
    "                                              "
    " struct VS_OUT                                "
    " {                                            "
    "     float4 ProjPos  : POSITION;\t\t\t        flo"
    "at2 TexCoord : TEXCOORD0;              };     "
    "                                              "
    "                                       VS_OUT "
    "main( VS_IN In )                       {      "
    "                                           VS_"
    "OUT Out;                                   Out"
    ".ProjPos = mul( matWVP, In.ObjPos );       Out"
    ".TexCoord = In.TexCoord;                   ret"
    "urn Out;                               }      "
    "                                      ";

// " sampler2D textureSampler : register(s0); ..." at 0x821214E8.
constexpr char kPixelShaderSource[] =
    " sampler2D textureSampler : register(s0);     "
    " float4 colour : register(c0);\t\t\t\t   \t\t\t\t\t\t\t\t\t"
    "\t\t    struct PS_IN                            "
    "      {                                       "
    "          float2 PixelPos  : VPOS;\t\t\t\t        "
    "float2 UV : TEXCOORD0;                    };  "
    "                                              "
    "                                          floa"
    "t4 main( PS_IN In ) : COLOR               {   "
    "                                              "
    "float4 texelColour = tex2D( textureSampler, In"
    ".UV );       return texelColour * colour;\t\t\t  "
    "  }                                           "
    " ";

static_assert(sizeof(kVertexShaderSource) - 1 == 1004 && sizeof(kPixelShaderSource) - 1 == 599);

constexpr D3DVertexElement kSpriteElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},  // POSITION
    {0, 16, 0x2C23A5, 0, 5, 0, 0}, // TEXCOORD0
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
};

// The colour each level's background takes.
constexpr float kLevelColours[kLevels][4] = {
    {1.0f, 0.65098041f, 0.91764712f, 1.0f}, {1.0f, 0.91764712f, 0.65098041f, 1.0f},
    {0.65098041f, 1.0f, 0.73725492f, 1.0f}, {0.65098041f, 0.73725492f, 1.0f, 1.0f},
    {1.0f, 0.65098041f, 0.65098041f, 1.0f}, {0.83137262f, 1.0f, 0.65098041f, 1.0f},
    {0.65098041f, 1.0f, 1.0f, 1.0f},        {0.83137262f, 0.65098041f, 1.0f, 1.0f},
};

Matrix44 Multiply(const Matrix44& a, const Matrix44& b)
{
    Matrix44 out;
    Matrix4_MultiplyUnaligned(&out.r[0].x, &a.r[0].x, &b.r[0].x);
    return out;
}

Matrix44 Translation(float x, float y, float z)
{
    Matrix44 out;
    Class82121B88_util_826FE130(&out, x, y, z);
    return out;
}

// Walls, floors and ceilings: the three solid tiles and their checkerboard copies.
bool IsSolid(int32_t tile)
{
    return tile == 1 || tile == 2 || tile == 3 || tile == 77 || tile == 78 || tile == 79;
}

// The tile at a column and row; outside the map there is none.
int32_t TileAt(const KlungosDLCLevel* level, int32_t column, int32_t row)
{
    if (column < 0 || column >= level->columnCount || row < 0 || row >= level->rowCount)
        return 0;
    return static_cast<int8_t>(level->tiles[level->columnCount * row + column]);
}

bool HasFlag(const Profile* player, uint32_t flag)
{
    return (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

// The button went down this frame.
bool Pressed(const KlungosDLCPad* pad, uint16_t button)
{
    return (pad->currentSample.buttons & button) && !(pad->previousSample.buttons & button);
}

// The same for a tick, which not every frame has.
bool PressedSinceTick(const KlungosDLCPad* pad, uint16_t button)
{
    return (pad->pressedSinceTick & button) != 0;
}

void ForgetPresses(KlungosDLC* dlc)
{
    for (KlungosDLCPad* const pad : dlc->pads)
        pad->pressedSinceTick = 0;
}

// A tick begins, so where things are is where they were before it.
void NotePlaces(KlungosDLC* dlc)
{
    const auto note = [](KlungosDLCSprite* sprite) { sprite->before = KlungoPlace_Of(*sprite); };
    dlc->scrollXBefore = dlc->scrollX;
    dlc->nearBackgroundScrollBefore = dlc->nearBackgroundScroll;
    dlc->farBackgroundScrollBefore = dlc->farBackgroundScroll;
    note(dlc->ship);
    note(dlc->levelBoss);
    for (KlungosDLCShot* const shot : dlc->shots)
        note(shot);
    if (!dlc->loadedLevel)
        return;
    for (KlungosDLCBlob* const blob : dlc->loadedLevel->blobs)
        note(blob);
    for (KlungosDLCBurst* const burst : dlc->loadedLevel->bursts)
    {
        for (KlungosDLCSprite* const piece : burst->children)
            note(piece);
    }
}

// A level's loop moves a sprite back, and where it was with it.
void ShiftBack(KlungosDLCSprite* sprite, float length)
{
    sprite->x -= length;
    sprite->before.x -= length;
    sprite->transformChanged = 1;
}

const KlungosDLCPad* PlayerPad(const KlungosDLC* dlc)
{
    return dlc->pads[dlc->playerSlot];
}

// KlungosDLC_PlaySoundCue at a volume.
void PlayCue(const KlungosDLC* dlc, const uint32_t* cue, float volume)
{
    const uint32_t workspace = dlc->world->audioWorkspace;
    Audio_PlayCueHash(cue, workspace, volume);
    Common_util_822617F0(nullptr, cue, nullptr, nullptr, workspace, false, nullptr, volume);
}

// Plays a sound on one of the machine's own emitters.
void PlayOn(KlungosDLC* dlc, AudioEmitterHandle* sound, const uint32_t* cue, float volume)
{
    sound->source = -1;
    Common_util_82261608(&dlc->world->audioWorkspace, sound, cue, nullptr, 0, nullptr, nullptr, volume);
}

void StopMusic(KlungosDLC* dlc)
{
    if (!dlc->world)
        return;
    Common_util_8239F790(&dlc->musicEmitter, true, 1);
    dlc->currentMusic = nullptr;
}

void ShowScene(KlungosDLC* dlc, int32_t scene)
{
    IngameView_ShowFullViewport(g_app->layoutStack, dlc, scene, g_session.players[0]);
}

void SetPosition(KlungosDLCSprite* sprite, float x, float y)
{
    sprite->x = x;
    sprite->y = y;
    sprite->transformChanged = 1;
}

void SetScale(KlungosDLCSprite* sprite, float x, float y)
{
    sprite->scaleX = x;
    sprite->scaleY = y;
    sprite->transformChanged = 1;
}

// Has the cabinet cover the picture, so that a wider one loses some of its top and bottom. The Xbox does it once, from
// the front buffer's size.
void PlaceCabinet(KlungosDLC* dlc)
{
    dlc->displayWidth = static_cast<int32_t>(g_displaySettings.width);
    dlc->displayHeight = static_cast<int32_t>(g_displaySettings.height);
    const float stretch = dlc->isWidescreen ? 1.0f : 1.3333334f;
    const float x = static_cast<float>(dlc->displayWidth) * 0.5f;
    const float y = static_cast<float>(dlc->displayHeight) * 0.5f;
    const float scale = Layout_CoveringScale();
    SetPosition(dlc->cabinet, x, y);
    SetScale(dlc->cabinet, scale * stretch, scale);
    SetPosition(dlc->gameSprite, x, y);
    SetScale(dlc->gameSprite, scale * stretch * 2.0f, scale * 2.0f);
}

template <typename T>
void DeleteAll(std::vector<T*>& items)
{
    for (auto it = items.begin(); it != items.end();)
    {
        delete *it;
        it = items.erase(it);
    }
}
} // namespace

KlungosDLCBase::KlungosDLCBase()
{
    for (int32_t i = 0; i < 4; ++i)
        pads[i] = new KlungosDLCPad{i, {}, {}, 0};
}

// 0x823C0E00 is KlungosDLCBase's deleting dtor: the body below, then Mem_Free.
// 0x823C0EB8
KlungosDLCBase::~KlungosDLCBase()
{
    for (KlungosDLCPad* const pad : pads)
        delete pad;
}

// 0x823C0E58. Each controller's sample moves to last frame's, then it's read again.
void Class82121B88_UpdatePadStates(KlungosDLCBase* pads)
{
    for (KlungosDLCPad* const pad : pads->pads)
    {
        pad->previousSample = pad->currentSample;
        platform::PadInput input = {};
        KlungosDLCPadSample& sample = pad->currentSample;
        sample.isConnected = platform::GetPadInput(static_cast<uint32_t>(pad->padIndex), &input) == 0;
        sample.buttons = input.buttons;
        sample.leftTrigger = input.leftTrigger;
        sample.rightTrigger = input.rightTrigger;
        sample.leftStickX = input.thumbLX;
        sample.leftStickY = input.thumbLY;
        sample.rightStickX = input.thumbRX;
        sample.rightStickY = input.thumbRY;
        pad->pressedSinceTick |= static_cast<uint16_t>(sample.buttons & ~pad->previousSample.buttons);
    }
}

// 0x823C0F70
KlungosDLCSprite::KlungosDLCSprite(D3DTexture* texture, D3DRect rect, KlungosDLCSprite* parent)
{
    KlungosDLCSprite_Init(this, texture, rect, parent);
}

// 0x823C0FC8
void KlungosDLCSprite_Init(KlungosDLCSprite* sprite, D3DTexture* texture, D3DRect rect, KlungosDLCSprite* parent)
{
    sprite->scaleX = 1.0f;
    sprite->scaleY = 1.0f;
    sprite->x = 0.0f;
    sprite->y = 0.0f;
    sprite->rotationAngle = 0.0f;
    for (float& channel : sprite->colour)
        channel = 1.0f;
    sprite->isVisible = 1;
    sprite->unkBD = 1;
    sprite->transformChanged = 1;
    sprite->pivotX = static_cast<float>(rect.x2 - rect.x1) * 0.5f;
    sprite->pivotY = static_cast<float>(rect.y2 - rect.y1) * 0.5f;
    KlungosDLCSprite_SetTexture(sprite, texture, rect);
    sprite->parent = parent;
    if (parent)
        parent->children.push_back(sprite);
}

// 0x823C10B0. The quad covers the rect, around the pivot, with the rect's texture coordinates.
void KlungosDLCSprite_SetTexture(KlungosDLCSprite* sprite, D3DTexture* texture, D3DRect rect)
{
    sprite->texture = texture;
    sprite->textureRect = rect;
    if (!texture)
        return;
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(texture, 0, &desc);
    const float width = static_cast<float>(desc.width);
    const float height = static_cast<float>(desc.height);
    const float w = static_cast<float>(rect.x2 - rect.x1);
    const float h = static_cast<float>(rect.y2 - rect.y1);
    const float left = static_cast<float>(rect.x1) / width;
    const float right = static_cast<float>(rect.x2) / width;
    const float top = static_cast<float>(rect.y1) / height;
    const float bottom = static_cast<float>(rect.y2) / height;
    const float px = sprite->pivotX;
    const float py = sprite->pivotY;
    sprite->vertices[0] = {-px, -py, 0.0f, 1.0f, left, top};
    sprite->vertices[1] = {w - px, -py, 0.0f, 1.0f, right, top};
    sprite->vertices[2] = {-px, h - py, 0.0f, 1.0f, left, bottom};
    sprite->vertices[3] = {w - px, h - py, 0.0f, 1.0f, right, bottom};
}

// 0x823C12A0
void KlungosDLCSprite_SetPivot(KlungosDLCSprite* sprite, const D3DXVector2* pivot)
{
    for (KlungosDLCSpriteVertex& vertex : sprite->vertices)
    {
        vertex.x += sprite->pivotX;
        vertex.y += sprite->pivotY;
    }
    sprite->pivotX = pivot->x;
    sprite->pivotY = pivot->y;
    for (KlungosDLCSpriteVertex& vertex : sprite->vertices)
    {
        vertex.x -= sprite->pivotX;
        vertex.y -= sprite->pivotY;
    }
    KlungosDLCSprite_SetTexture(sprite, sprite->texture, sprite->textureRect);
}

// 0x823C1328. Scale, then rotation, then position.
const Matrix44* KlungosDLCSprite_GetTransform(KlungosDLCSprite* sprite)
{
    if (sprite->transformChanged)
    {
        Matrix44 scale;
        Matrix44 rotation;
        Common_util_826FE018(&scale, sprite->scaleX, sprite->scaleY, 1.0f);
        Class82121B88_util_826FE200(&rotation, sprite->rotationAngle);
        const Matrix44 translation = Translation(sprite->x, sprite->y, 0.0f);
        sprite->transform = Multiply(Multiply(scale, rotation), translation);
        sprite->transformChanged = 0;
    }
    return &sprite->transform;
}

// 0x823C1458
const char* KlungosDLCSprite::vf0()
{
    return "Sprite";
}

// 0x823C0F18 is KlungosDLCSprite's deleting dtor: the body below, then Mem_Free.
// 0x823C1468. The children go with it, and it leaves its parent's.
KlungosDLCSprite::~KlungosDLCSprite()
{
    for (KlungosDLCSprite* const child : children)
    {
        child->parent = nullptr;
        delete child;
    }
    if (parent)
    {
        std::vector<KlungosDLCSprite*>& siblings = parent->children;
        const auto it = std::find(siblings.begin(), siblings.end(), this);
        if (it != siblings.end())
            siblings.erase(it);
        parent = nullptr;
    }
}

// 0x823C16F8. The shaders are compiled from source; the screen size follows the front buffer.
KlungosDLCRenderer::KlungosDLCRenderer(D3DDevice* device)
    : renderDevice(device), vertexShader(nullptr), pixelShader(nullptr), vertexDeclaration(nullptr), savedVertexShader(nullptr), savedPixelShader(nullptr), savedDeclaration(nullptr)
{
    vertexDeclaration = D3DDevice_CreateVertexDeclaration(kSpriteElements);
    D3DXBuffer* shader = nullptr;
    D3DXBuffer* errors = nullptr;
    if (ShaderCompiler_CompileFromMemory(kVertexShaderSource, sizeof(kVertexShaderSource) - 1, nullptr, nullptr, "main",
                                         "vs_2_0", 0, &shader, &errors, nullptr) >= 0)
    {
        vertexShader = D3DDevice_CreateVertexShader(shader->GetBufferPointer());
        shader->Release();
        shader = nullptr;
    }
    if (ShaderCompiler_CompileFromMemory(kPixelShaderSource, sizeof(kPixelShaderSource) - 1, nullptr, nullptr, "main",
                                         "ps_2_0", 0, &shader, &errors, nullptr) >= 0)
    {
        pixelShader = D3DDevice_CreatePixelShader(shader->GetBufferPointer());
        shader->Release();
        KlungosDLCRenderer_SetScreenSize(this, static_cast<int32_t>(g_displaySettings.width),
                                         static_cast<int32_t>(g_displaySettings.height));
    }
}

// 0x823C18F0 is KlungosDLCRenderer's deleting dtor: the body below, then Mem_Free.
// 0x823C2658
KlungosDLCRenderer::~KlungosDLCRenderer()
{
    Resource_UnbindVertexDeclAndRelease(&vertexDeclaration);
    Resource_UnbindPixelShaderAndRelease(&pixelShader);
    Resource_UnbindVertexShaderAndRelease(&vertexShader);
}

// 0x823C1948. Pixel centres, then pixels to clip space with y down.
void KlungosDLCRenderer_SetScreenSize(KlungosDLCRenderer* renderer, int32_t width, int32_t height)
{
    const Matrix44 centre = Translation(-0.5f, -0.5f, 0.0f);
    Matrix44 scale;
    Common_util_826FE018(&scale, 2.0f / static_cast<float>(width), 2.0f / static_cast<float>(height), 0.0f);
    const Matrix44 offset = Translation(-1.0f, -1.0f, 0.0f);
    Matrix44 flip;
    Common_util_826FE018(&flip, 1.0f, -1.0f, 1.0f);
    renderer->projection = Multiply(Multiply(Multiply(centre, scale), offset), flip);
}

// 0x823C1AC8. Saves the device state it changes, then sets its shaders, blending and point filtering.
void KlungosDLCRenderer_SetRenderState(KlungosDLCRenderer* renderer)
{
    D3DDevice* device = renderer->renderDevice;
    D3DVertexDeclaration* const declaration = device->vertexDeclaration;
    if (declaration)
        D3DResource_AddRef(declaration);
    renderer->savedDeclaration = declaration;
    device->vertexDeclaration = renderer->vertexDeclaration;
    device->dirtyStates |= 0x80000;
    void* const vertexShader = device->vertexShader;
    if (vertexShader)
        D3DResource_AddRef(vertexShader);
    renderer->savedVertexShader = static_cast<D3DVertexShader*>(vertexShader);
    void* const pixelShader = device->pixelShader;
    if (pixelShader)
        D3DResource_AddRef(pixelShader);
    renderer->savedPixelShader = static_cast<D3DPixelShader*>(pixelShader);
    D3DDevice_SetVertexShader(device, renderer->vertexShader);
    D3DDevice_SetPixelShader(device, renderer->pixelShader);
    device = renderer->renderDevice;
    renderer->savedBlendEnable = device->blendEnable >> 31;
    renderer->savedSrcBlend = device->blendModes & 0x1F;
    renderer->savedDestBlend = (device->blendModes >> 8) & 0x1F;
    renderer->savedCullMode = device->rasterMode & 7;
    renderer->savedHalfPixelOffset = device->halfPixelOffset & 1;
    const uint32_t fetch3 = device->fetchConstants[0][3];
    const uint32_t fetch4 = device->fetchConstants[0][4];
    renderer->savedMagFilter = (fetch4 >> 10) & 1 ? 4 : (fetch3 >> 19) & 3;
    D3DDevice_SetStateBit31(device, 1);
    D3DDevice_SetStateBits0(device, 6);
    D3DDevice_SetStateBits8(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_SetSamplerMagFilter(device, 0, 0);
}

// 0x823C1C68. The sprite, then its children under it.
void KlungosDLCRenderer_DrawSprite(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite, Matrix44 parent)
{
    if (!sprite->isVisible)
        return;
    const Matrix44 world = Multiply(*KlungosDLCSprite_GetTransform(sprite), parent);
    if (sprite->texture)
    {
        const Matrix44 transform = Multiply(world, renderer->projection);
        D3DDevice_SetTexture(renderer->renderDevice, 0, sprite->texture, 0x80000000);
        D3DDevice_SetVertexShaderConstantF(renderer->renderDevice, 0, &transform.r[0].x, 4, 1ull << 63);
        D3DDevice* const device = renderer->renderDevice;
        std::memcpy(device->pixelConstant0, sprite->colour, sizeof(device->pixelConstant0));
        device->dirtyPixelConstants |= 1ull << 63;
        if (void* const vertices = D3DDevice_BeginVertices(device, 6, 4, sizeof(KlungosDLCSpriteVertex)))
        {
            std::memcpy(vertices, sprite->vertices, sizeof(sprite->vertices));
            device->commandPosition = device->verticesEnd;
        }
    }
    for (KlungosDLCSprite* const child : sprite->children)
        KlungosDLCRenderer_DrawSprite(renderer, child, world);
}

// 0x823C1F68. The children, then the sprite over them.
void KlungosDLCRenderer_DrawSpriteChildrenFirst(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite, Matrix44 parent)
{
    if (!sprite->isVisible)
        return;
    const Matrix44 world = Multiply(*KlungosDLCSprite_GetTransform(sprite), parent);
    for (KlungosDLCSprite* const child : sprite->children)
        KlungosDLCRenderer_DrawSprite(renderer, child, world);
    if (!sprite->texture)
        return;
    const Matrix44 transform = Multiply(world, renderer->projection);
    D3DDevice_SetTexture(renderer->renderDevice, 0, sprite->texture, 0x80000000);
    D3DDevice_SetVertexShaderConstantF(renderer->renderDevice, 0, &transform.r[0].x, 4, 1ull << 63);
    D3DDevice* const device = renderer->renderDevice;
    std::memcpy(device->pixelConstant0, sprite->colour, sizeof(device->pixelConstant0));
    device->dirtyPixelConstants |= 1ull << 63;
    if (void* const vertices = D3DDevice_BeginVertices(device, 6, 4, sizeof(KlungosDLCSpriteVertex)))
    {
        std::memcpy(vertices, sprite->vertices, sizeof(sprite->vertices));
        device->commandPosition = device->verticesEnd;
    }
}

// 0x823C2268
void KlungosDLCRenderer_DrawSpriteWithMatrix(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite, Matrix44 parent)
{
    KlungosDLCRenderer_DrawSprite(renderer, sprite, parent);
}

// 0x823C22E8
void Class82121B88_shared_823C22E8(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite, Matrix44 parent)
{
    const float x = sprite->x;
    const float y = sprite->y;
    SetPosition(sprite, static_cast<float>(static_cast<int32_t>(x + 0.5f)),
                static_cast<float>(static_cast<int32_t>(y + 0.5f)));
    KlungosDLCRenderer_DrawSprite(renderer, sprite, parent);
    SetPosition(sprite, x, y);
}

// 0x823C23F0
void Class82121B88_vf1_helper_823C23F0(KlungosDLCRenderer* renderer, KlungosDLCSprite* sprite)
{
    KlungosDLCRenderer_DrawSprite(renderer, sprite, *Matrix4_GetIdentity());
}

// 0x823C2530. Puts back what KlungosDLCRenderer_SetRenderState saved.
void Class82121B88_RestoreRenderState(KlungosDLCRenderer* renderer)
{
    D3DDevice* device = renderer->renderDevice;
    device->vertexDeclaration = renderer->savedDeclaration;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(renderer->renderDevice, renderer->savedVertexShader);
    D3DDevice_SetPixelShader(renderer->renderDevice, renderer->savedPixelShader);
    if (renderer->savedVertexShader)
    {
        D3DResource_Release(renderer->savedVertexShader);
        renderer->savedVertexShader = nullptr;
    }
    if (renderer->savedPixelShader)
    {
        D3DResource_Release(renderer->savedPixelShader);
        renderer->savedPixelShader = nullptr;
    }
    if (renderer->savedDeclaration)
    {
        D3DResource_Release(renderer->savedDeclaration);
        renderer->savedDeclaration = nullptr;
    }
    D3DDevice_SetStateBit31(renderer->renderDevice, renderer->savedBlendEnable);
    D3DDevice_SetStateBits0(renderer->renderDevice, renderer->savedSrcBlend);
    D3DDevice_SetStateBits8(renderer->renderDevice, renderer->savedDestBlend);
    device = renderer->renderDevice;
    device->rasterMode = (device->rasterMode & ~7u) | (renderer->savedCullMode & 7);
    device->dirtyStates |= 0x40;
    device->halfPixelOffset = (device->halfPixelOffset & ~1u) | (renderer->savedHalfPixelOffset & 1);
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_SetSamplerMagFilter(renderer->renderDevice, 0, renderer->savedMagFilter);
}

// 0x823C26A8. The hit frames are shown for a few frames after a shot bounces off.
KlungosDLCBlob::KlungosDLCBlob(KlungosDLC* dlc, D3DXVector2 position, D3DRect frame0, D3DRect frame1, D3DRect frame2,
                             D3DRect hit0, D3DRect hit1, D3DRect hit2, int32_t direction, int32_t kind)
    : KlungosDLCSprite(dlc->spriteSheet, frame0, nullptr)
{
    dlcGame = dlc;
    growSpeed = 0.12f;
    isUpsideDown = 0;
    gravity = 0.52f;
    unk114 = 0.0f;
    fallSpeed = 0.0f;
    fallDirection = direction;
    isFromBoss = 0;
    isShotproof = kind;
    halfHeight = static_cast<float>(frame0.y2 - frame0.y1) * 0.32f;
    halfWidth = halfHeight;
    if (direction)
    {
        const D3DRect inner = {frame0.x1 + 1, frame0.y1 + 1, frame0.x2 - 1, frame0.y2 - 1};
        KlungosDLCSprite_SetTexture(this, texture, inner);
        const D3DXVector2 pivot = {static_cast<float>(inner.x2 - inner.x1) * 0.5f,
                                   static_cast<float>(inner.y2 - inner.y1) * 0.5f};
        KlungosDLCSprite_SetPivot(this, &pivot);
    }
    sequenceLength = 6;
    ticksPerStep = 3;
    stepTicks = 0;
    sequenceStep = static_cast<int32_t>(position.x * 0.03125f) % 6;
    SetPosition(this, position.x, position.y);
    frameRects[0] = frame0;
    frameRects[1] = frame1;
    frameRects[2] = frame2;
    hitRects[0] = hit0;
    hitRects[1] = hit1;
    hitRects[2] = hit2;
    constexpr int32_t kSequence[6] = {2, 1, 0, 0, 1, 2};
    std::copy(std::begin(kSequence), std::end(kSequence), frameSequence);
    hitFramesLeft = 0;
    KlungosDLCSprite_SetTexture(this, texture, frame0);
}

// 0x823C29E8 is KlungosDLCBlob's deleting dtor: KlungosDLCSprite's body, then Mem_Free.

// 0x823C2A40. Grows back to full size, falls, lands on solid tiles and stacks on the blobs below.
void KlungosDLCBlob::Update(float)
{
    float size = std::fabs(scaleX);
    if (size != 1.0f)
    {
        size = std::min(size + growSpeed, 1.0f);
        SetScale(this, size, isUpsideDown ? -size : size);
    }
    const int32_t direction = fallDirection;
    const float sign = static_cast<float>(direction);
    transformChanged = 1;
    fallSpeed = gravity * sign + fallSpeed;
    y += fallSpeed;
    KlungosDLCLevel* const level = dlcGame->loadedLevel;
    D3DXVector2 probe = {x, y + halfHeight * sign};
    if (direction == -1)
        probe.y -= 1.0f;
    const int32_t row = static_cast<int32_t>(probe.y / static_cast<float>(level->tileHeight));
    if (IsSolid(KlungosDLCLevel_GetTileAtPos(level, probe)))
    {
        transformChanged = 1;
        y = static_cast<float>(level->tileHeight * row) - halfHeight * sign;
        if (direction == -1)
        {
            transformChanged = 1;
            y = static_cast<float>(level->tileHeight) + y + 1.0f;
        }
        fallSpeed = 0.0f;
    }
    for (KlungosDLCBlob* const other : level->blobs)
    {
        if (other == this || !direction || std::fabs(other->x - x) > 10.0f)
            continue;
        if ((other->y < y && direction == 1) || (other->y > y && direction == -1))
            continue;
        if (halfHeight + y > other->y - halfHeight && y - halfHeight < other->y + halfHeight)
        {
            y = other->y - halfHeight * sign * 2.0f;
            transformChanged = 1;
            fallSpeed = other->fallSpeed;
        }
    }
}

// Built inside KlungosDLC's constructor: centred at the bottom of the game, with its fill as a child.
KlungosDLCHealthBar::KlungosDLCHealthBar(KlungosDLC* dlc) : KlungosDLCSprite(dlc->spriteSheet, dlc->spriteRects[kRectBar], nullptr)
{
    SetPosition(this, static_cast<float>(dlc->screenWidth) * 0.5f, static_cast<float>(dlc->screenHeight) * 0.96f);
    fillRect = dlc->spriteRects[kRectBarFill];
    fillSprite = new KlungosDLCSprite(dlc->spriteSheet, fillRect, this);
    Class82121B88_util_823C2D90(this, 1.0f);
}

// 0x823C2D10 is KlungosDLCHealthBar's deleting dtor: the body below, KlungosDLCSprite's, then Mem_Free.
KlungosDLCHealthBar::~KlungosDLCHealthBar()
{
    delete fillSprite;
}

// 0x823C2D90. Cuts the fill's rect to the fraction.
void Class82121B88_util_823C2D90(KlungosDLCHealthBar* bar, float fraction)
{
    bar->fillFraction = fraction;
    D3DRect rect = bar->fillRect;
    rect.x2 = rect.x1 + static_cast<int32_t>(static_cast<float>(rect.x2 - rect.x1) * fraction);
    KlungosDLCSprite_SetTexture(bar->fillSprite, bar->fillSprite->texture, rect);
}

// 0x823C2E28
int32_t Rand_IntRange(int32_t from, int32_t to)
{
    if (from == to)
        return from;
    return from + std::rand() % (to - from);
}

// 0x823C2E80
KlungosDLCBoss::KlungosDLCBoss(KlungosDLC* dlc, D3DRect frame0, D3DRect frame1, D3DRect frame2)
    : KlungosDLCSprite(dlc->spriteSheet, frame0, nullptr)
{
    dlcGame = dlc;
    hitHalfWidth = static_cast<float>(frame0.x2 - frame0.x1) * 0.2f;
    hitHalfHeight = static_cast<float>(frame0.y2 - frame0.y1) * 0.29f;
    bobLimitSpeed = 2.0f;
    hitsTaken = 0;
    x = 246.0f;
    hitsToDefeat = 24;
    y = -40.0f;
    frameIndex = 0;
    bobPhaseSpeed = 0.1f;
    frameCount = 2;
    frameTicks = 0;
    ticksPerFrame = 6;
    transformChanged = 1;
    KlungosDLCShip_util_823C30C0(this);
    dropCount = 0;
    framesSinceDrop = 0;
    fewestDropFrames = 30;
    mostDropFrames = 70;
    framesToNextDrop = std::rand() % (mostDropFrames - 30) + 30;
    frameRects[0] = frame0;
    frameRects[1] = frame1;
    frameRects[2] = frame2;
    KlungosDLCSprite_SetTexture(this, texture, frame0);
}

// 0x823C3068 is KlungosDLCBoss's deleting dtor: KlungosDLCSprite's body, then Mem_Free.

// 0x823C30C0. Back to an unhurt, unseen boss that doesn't drop blobs.
void KlungosDLCShip_util_823C30C0(KlungosDLCBoss* boss)
{
    SetScale(boss, 1.0f, 1.0f);
    boss->opacity = 0.0f;
    boss->fadeInSpeed = 0.0f;
    boss->colour[0] = 1.0f;
    boss->colour[1] = 1.0f;
    boss->colour[2] = 1.0f;
    boss->colour[3] = 0.0f;
    boss->defeatState = 0;
    boss->transformChanged = 1;
    boss->hitsTaken = 0;
    boss->dropTiming = 0;
    boss->bobPhase = 0.0f;
    boss->framesSinceDrop = 0;
    boss->rotationAngle = 0.0f;
    boss->fewestDropFrames = INT_MAX;
    boss->mostDropFrames = INT_MAX;
    boss->gravity = 0.55f;
    boss->fallSpeed = 0.0f;
    boss->spinAngle = kHalfPi;
    boss->spinSpeed = 0.085f;
    boss->framesToNextDrop = Rand_IntRange(INT_MAX, INT_MAX);
    boss->dropDirection = 0;
    boss->dropKind = 1;
    boss->bobLimits[0] = -40.0f;
    boss->bobLimits[1] = -40.0f;
    boss->targetBobLimits[0] = -40.0f;
    boss->targetBobLimits[1] = -40.0f;
}

// 0x823C31A0. Drops a blob: dropDirection picks which way it falls and dropKind its kind, some by the drop's count.
void KlungosDLCBoss_vf1_helper(KlungosDLCBoss* boss)
{
    KlungosDLC* const dlc = boss->dlcGame;
    const int32_t count = boss->dropCount;
    const int32_t second = count % 2;
    const int32_t third = count % 3;
    int32_t mixed = second;
    if (std::rand() % 3 == 0)
        mixed = 1 - second;
    int32_t direction = 0;
    switch (boss->dropDirection)
    {
    case 0:
        direction = 1;
        break;
    case 1:
        direction = -1;
        break;
    case 3:
        direction = second == 0 ? 1 : -1;
        break;
    case 4:
        direction = mixed == 0 ? 1 : -1;
        break;
    default:
        break;
    }
    int32_t kind = 0;
    switch (boss->dropKind)
    {
    case 0:
        kind = 1;
        break;
    case 2:
        kind = second != 0;
        break;
    case 3:
        kind = third >= 2;
        break;
    case 4:
        kind = third >= 1;
        break;
    default:
        break;
    }
    const D3DRect* const rects = dlc->spriteRects;
    D3DRect frames[3];
    D3DRect hits[3];
    if (direction == 0)
    {
        const int32_t first = kind ? kRectBlobFirst : kRectBlobOther;
        for (int32_t i = 0; i < 3; ++i)
        {
            frames[i] = rects[first + i];
            hits[i] = rects[kRectBlobHit + i];
        }
    }
    else
    {
        const D3DRect frame = direction == 1 ? rects[kind ? 19 : 21] : rects[kind ? 20 : 22];
        const D3DRect hit = rects[direction == 1 ? kRectBlobDown : kRectBlobUp];
        for (int32_t i = 0; i < 3; ++i)
        {
            frames[i] = frame;
            hits[i] = hit;
        }
    }
    KlungosDLCBlob* const blob = new KlungosDLCBlob(dlc, D3DXVector2{boss->x, boss->y}, frames[0], frames[1],
                                                  frames[2], hits[0], hits[1], hits[2], direction, kind);
    blob->isFromBoss = 1;
    blob->x -= 6.0f;
    blob->y += static_cast<float>(2 * direction);
    SetScale(blob, 0.0f, 0.0f);
    dlc->loadedLevel->blobs.push_back(blob);
    KlungosDLC_PlaySoundCue(dlc, &dlc->bossDropCue);
}

// 0x823C3B30. The drop timings: none, never, then ever shorter waits between drops.
void KlungosDLCBoss_util_helper(KlungosDLCBoss* boss, int32_t timing)
{
    struct Timing
    {
        int32_t start;
        int32_t fewest;
        int32_t most;
    };
    static constexpr Timing kTimings[] = {
        {0, INT_MAX, INT_MAX}, {INT_MAX - 1, INT_MAX, INT_MAX}, {0, 45, 90}, {0, 30, 70}, {0, 25, 50},
        {0, 20, 35},           {0, 18, 25},                     {0, 15, 18}, {0, 4, 4},
    };
    boss->dropTiming = timing;
    if (timing < 0 || timing >= static_cast<int32_t>(std::size(kTimings)))
        return;
    const Timing& entry = kTimings[timing];
    boss->framesSinceDrop = entry.start;
    boss->fewestDropFrames = entry.fewest;
    boss->mostDropFrames = entry.most;
    boss->framesToNextDrop = Rand_IntRange(entry.most, entry.fewest);
}

// 0x823C3CD8. Applies the level's events passed between from and to, within the player's loop.
void KlungosDLCBoss_ApplyTimelineEvents(KlungosDLCBoss* boss, float from, float to)
{
    KlungosDLC* const dlc = boss->dlcGame;
    KlungosDLCLevel* const level = dlc->loadedLevel;
    const int32_t loopIndex = dlc->ship->loopIndex;
    const KlungosDLCLevel_Loop* const loop = loopIndex != -1 ? &level->loops[loopIndex] : nullptr;
    for (const KlungosDLCLevel_Event& event : level->bossEvents)
    {
        if (loop && to > loop->endX)
        {
            const float length = loop->endX - loop->startX;
            from -= length;
            to -= length;
        }
        if (!(event.x > from && event.x <= to))
            continue;
        switch (event.eventKind)
        {
        case 0:
            boss->targetBobLimits[0] = static_cast<float>(static_cast<uint32_t>(event.setting));
            break;
        case 1:
            boss->targetBobLimits[1] = static_cast<float>(event.setting);
            break;
        case 2:
            boss->dropDirection = event.setting;
            break;
        case 3:
            boss->dropKind = event.setting;
            break;
        case 4:
            KlungosDLCBoss_util_helper(boss, event.setting);
            break;
        default:
            break;
        }
    }
}

// 0x823C3E70. Fades in, animates, keeps pace with the ship and bobs, dropping blobs; once beaten it spins and falls.
void KlungosDLCBoss::Update(float)
{
    KlungosDLC* const dlc = dlcGame;
    if (fadeInSpeed != 0.0f)
    {
        const float alpha = std::min(fadeInSpeed + opacity, 1.0f);
        opacity = alpha;
        colour[0] = 1.0f;
        colour[1] = 1.0f;
        colour[2] = 1.0f;
        colour[3] = alpha;
    }
    if (y > 0.0f)
        fadeInSpeed = 0.01f;
    if (++frameTicks >= ticksPerFrame)
    {
        frameTicks -= ticksPerFrame;
        frameIndex = (frameIndex + 1) % frameCount;
        KlungosDLCSprite_SetTexture(this, texture, frameRects[frameIndex]);
        if (defeatState == 1 || defeatState == 2 || defeatState == 3)
            KlungosDLCSprite_SetTexture(this, texture, dlc->spriteRects[kRectBossDown]);
    }
    const float previous = x;
    x += dlc->ship->flySpeed;
    transformChanged = 1;
    KlungosDLCBoss_ApplyTimelineEvents(this, previous, x);
    switch (defeatState)
    {
    case 1:
    {
        spinAngle += spinSpeed;
        const float angle = spinAngle;
        float rotation = (angle - kHalfPi) * 3.0f;
        float size = -std::cos(angle) * -(((angle - kHalfPi) * 0.079577468f) * 5.0f - 2.5f) + 1.0f;
        if (spinAngle >= 7.853982f)
        {
            spinAngle = 0.0f;
            rotation = 0.0f;
            defeatState = 2;
            size = 1.0f;
        }
        rotationAngle = rotation;
        SetScale(this, size, size);
        break;
    }
    case 2:
        spinAngle += 1.0f;
        if (spinAngle > 25.0f)
        {
            defeatState = 3;
            KlungosDLC_PlaySoundCue(dlc, &dlc->bossFallCue);
        }
        break;
    case 3:
        SetScale(this, 1.0f, -1.0f);
        fallSpeed += gravity;
        y += fallSpeed;
        break;
    default:
    {
        for (int32_t i = 0; i < 2; ++i)
        {
            float& current = bobLimits[i];
            const float target = targetBobLimits[i];
            if (current == target)
                continue;
            if (std::fabs(current - target) >= bobLimitSpeed)
                current = current >= target ? current - bobLimitSpeed : current + bobLimitSpeed;
            else
                current = target;
        }
        const float middle = (bobLimits[1] + bobLimits[0]) * 0.5f;
        const float amplitude = middle - bobLimits[0];
        bobPhase += bobPhaseSpeed;
        if (bobPhase > 3.1415927f)
            bobPhase -= kTwoPi;
        transformChanged = 1;
        y = std::sin(bobPhase) * amplitude + middle;
        framesSinceDrop = framesSinceDrop == INT_MAX ? 0 : framesSinceDrop + 1;
        if (framesSinceDrop >= framesToNextDrop)
        {
            framesSinceDrop = 0;
            framesToNextDrop = Rand_IntRange(mostDropFrames, fewestDropFrames);
            ++dropCount;
            KlungosDLCBoss_vf1_helper(this);
        }
        break;
    }
    }
}

// 0x823C41D0 is KlungosDLCShot's deleting dtor: KlungosDLCSprite's body, then Mem_Free.

// 0x823C4228
void KlungosDLCShot::Update(float)
{
    x += speed;
    transformChanged = 1;
}

// 0x823C4248. The pieces start in a ring of radius 3.
KlungosDLCBurst::KlungosDLCBurst(KlungosDLC* dlc, D3DXVector2 position, D3DRect rect)
    : KlungosDLCSprite(nullptr, D3DRect{0, 0, 0, 0}, nullptr)
{
    x = position.x;
    y = position.y;
    framesLeft = 5;
    pieceSpeed = 5.0f;
    transformChanged = 1;
    pieceCount = 6;
    dlcGame = dlc;
    for (int32_t i = 0; i < pieceCount; ++i)
    {
        Matrix44 rotation;
        Class82121B88_util_826FE200(&rotation, static_cast<float>(i) / static_cast<float>(pieceCount) * kTwoPi);
        const D3DXVector2 start = {0.0f, 3.0f};
        D3DXVector2 offset;
        Class82121B88_util_826FDF70(&offset, &start, &rotation);
        KlungosDLCSprite* const piece = new KlungosDLCSprite(dlc->spriteSheet, rect, this);
        SetPosition(piece, offset.x, offset.y);
    }
}

// 0x823C43C8 is KlungosDLCBurst's deleting dtor: KlungosDLCSprite's body, then Mem_Free.

// 0x823C4420. The pieces fly out and fade.
void KlungosDLCBurst::Update(float)
{
    for (int32_t i = 0; i < pieceCount; ++i)
    {
        Matrix44 rotation;
        Class82121B88_util_826FE200(&rotation, static_cast<float>(i) / static_cast<float>(pieceCount) * kTwoPi);
        const D3DXVector2 step = {0.0f, pieceSpeed};
        D3DXVector2 offset;
        Class82121B88_util_826FDF70(&offset, &step, &rotation);
        KlungosDLCSprite* const piece = children[i];
        SetPosition(piece, piece->x + offset.x, piece->y + offset.y);
        piece->colour[3] = static_cast<float>(framesLeft) * 0.2f;
    }
    framesLeft = std::max(framesLeft - 1, 0);
}

// 0x823C4610
bool KlungosDLC::vf2()
{
    return hasQuit != 0;
}

// 0x823C4618. Reads the level, puts the level's pilot in the ship and tints the background.
void KlungosDLC_LoadLevel(KlungosDLC* dlc, int32_t level)
{
    delete dlc->loadedLevel;
    dlc->loadedLevel = nullptr;
    void* const data = Asset_Get(&dlc->levelAssets[level], 0);
    dlc->loadedLevel = new KlungosDLCLevel(dlc, static_cast<const int32_t*>(data));
    Asset_Release(data);
    dlc->currentLevel = level;
    KlungosDLCShip* const player = dlc->ship;
    player->pilotRectIndex = level + kRectPilot;
    KlungosDLCSprite_SetTexture(player->pilot, player->pilot->texture, dlc->spriteRects[level + kRectPilot]);
    dlc->unk6C = 0;
    dlc->haveCreditsEnded = 0;
    dlc->backgroundColour = dlc->backgroundColours[level];
    for (KlungosDLCSprite* const layer : dlc->backgroundLayers)
    {
        for (KlungosDLCSprite* const half : layer->children)
            std::memcpy(half->colour, dlc->backgroundColour, sizeof(half->colour));
    }
}

// 0x823C47E0. On a first play the level flags start over with the first level open.
KlungosDLC::KlungosDLC(D3DTexture* sheet, const AssetId* const* levels, const uint32_t* dialog0,
                       const uint32_t* dialog1, const uint32_t* dialog2, const uint32_t* dialog3, const uint32_t* cues)
{
    D3DDevice* const device = g_device;
    ship = nullptr;
    levelBoss = nullptr;
    world = nullptr;
    playerSlot = 0;
    currentScreen = 0;
    requestedScreen = 0;
    scrollX = 0.0f;
    isDialogOpen = 0;
    nearBackgroundScroll = 0.0f;
    isPaused = 0;
    farBackgroundScroll = 0.0f;
    hasQuit = 0;
    unkE4 = 0;
    openLevelCount = 0;
    unk6C = 0;
    haveCreditsEnded = 0;
    std::memcpy(backgroundColours, kLevelColours, sizeof(backgroundColours));
    backgroundColour = backgroundColours[4];
    for (int32_t i = 0; i < kLevels; ++i)
        levelAssets[i] = *levels[i];
    menuMusic = cues[0];
    levelMusic = cues[1];
    bossMusic = cues[2];
    levelWonCue = cues[3];
    gameOverCue = cues[4];
    jumpCue = cues[5];
    shotCue = cues[6];
    dyingCue = cues[7];
    pickupCue = cues[8];
    normalModeCue = cues[9];
    startCue = cues[10];
    bossDropCue = cues[11];
    bossHitCue = cues[12];
    bossDefeatedCue = cues[13];
    bossFallCue = cues[14];
    blobHitCue = cues[15];
    blobBurstCue = cues[16];
    disabledPressCue = cues[17];
    selectionCue = cues[18];
    pressCue = cues[19];
    backCue = cues[20];
    maxShots = 1;
    loadedLevel = nullptr;
    currentMusic = nullptr;
    gameWonDialog = *dialog0;
    levelWonDialog = *dialog1;
    creditsDialog = *dialog2;
    unk404 = *dialog3;
    screenWidth = 320;
    screenHeight = 240;
    Profile* const player = g_session.players[0];
    for (int32_t i = 0; i < kLevelFlags; ++i)
    {
        if (HasFlag(player, kFirstLevelFlag + i))
            ++openLevelCount;
    }
    if (!openLevelCount)
    {
        for (int32_t i = 0; i < kLevelFlags; ++i)
            Player_ClearProgressBit(g_session.players[0], 0, kFirstLevelFlag + i);
        Player_SetFlag(g_session.players[0], 0, kFlagFirstOpen, true);
        openLevelCount = 1;
    }
    currentLevel = 0;
    spriteRects = kDlcSpriteRects;
    renderDevice = device;
    spriteSheet = sheet;
    canSkipCredits = openLevelCount == kLevelFlags;
    musicEmitter = {nullptr, 0xFFFFFFFF, -1};
    Common_util_821ED008(musicEmitter.emitter, 1.0f);
    jingleEmitter = {nullptr, 0xFFFFFFFF, -1};
    Common_util_821ED008(jingleEmitter.emitter, 1.0f);

    isWidescreen = g_isWidescreen != 0;
    Group82700178(renderDevice, kRenderWidth, kRenderHeight, 1, 1, kRenderFormat, 0, &gameTexture);
    gameTarget = D3DDevice_CreateSurface(kRenderWidth, kRenderHeight, kRenderFormat, 0, nullptr);
    renderer = new KlungosDLCRenderer(renderDevice);
    cabinet = new KlungosDLCSprite(spriteSheet, spriteRects[kRectCabinet], nullptr);
    menuBackdrop = new KlungosDLCSprite(spriteSheet, spriteRects[kRectMenus], nullptr);
    SetPosition(menuBackdrop, static_cast<float>(screenWidth) * 0.5f, static_cast<float>(screenHeight) * 0.5f);
    gameSprite = new KlungosDLCSprite(gameTexture, D3DRect{0, 0, screenWidth, screenHeight}, nullptr);
    PlaceCabinet(this);

    const D3DXVector2 corner = {0.0f, 0.0f};
    for (int32_t i = 0; i < 3; ++i)
    {
        KlungosDLCSprite* const layer = new KlungosDLCSprite(nullptr, D3DRect{0, 0, 0, 0}, nullptr);
        backgroundLayers[i] = layer;
        for (int32_t j = 0; j < 2; ++j)
        {
            KlungosDLCSprite* const half = new KlungosDLCSprite(spriteSheet, spriteRects[kRectLayer + i], layer);
            SetPosition(half, static_cast<float>(j) * static_cast<float>(kLayerWidth), 0.0f);
            KlungosDLCSprite_SetPivot(half, &corner);
        }
    }
    for (int32_t i = 0; i < kTileSprites; ++i)
    {
        tileSprites[i] = new KlungosDLCSprite(spriteSheet, spriteRects[i], nullptr);
        KlungosDLCSprite_SetPivot(tileSprites[i], &corner);
    }
    levelBoss = new KlungosDLCBoss(this, spriteRects[kRectBoss], spriteRects[kRectBoss], spriteRects[kRectBossHit]);
    healthBar = new KlungosDLCHealthBar(this);
    ship = new KlungosDLCShip(this);
    requestedScreen = kDlcSplash;
    g_klungosDLC = this;
}

// 0x823C51A0 is KlungosDLC's deleting dtor: the body below, then Mem_Free.

// 0x823C5250
void Class82121B88_util_823C5250(KlungosDLC* dlc, const uint32_t* music)
{
    if (dlc->world)
        Common_util_8239F790(&dlc->musicEmitter, true, 1);
    dlc->currentMusic = music;
}

// 0x823C52A8. Starts the music again once it ends; unpauses it.
void Class82121B88_vf0_helper_823C52A8(KlungosDLC* dlc)
{
    const uint32_t* const music = dlc->currentMusic;
    if (!AudioEmitter_IsPlaying(&dlc->musicEmitter) && (music == &dlc->menuMusic || music == &dlc->levelMusic || music == &dlc->bossMusic))
    {
        const float volume = music == &dlc->levelMusic ? 0.95f : 0.725f;
        PlayOn(dlc, &dlc->musicEmitter, music, volume);
    }
    else if (EntitySceneControlBanjoXKlungosArcade_util_82B48A08(dlc->musicEmitter.emitter))
    {
        Audio_PauseSound(dlc->musicEmitter.emitter, false);
    }
}

// 0x823C53A8. Moves the shots; they go off screen, into solid tiles or into the boss.
void Class82121B88_vf0_helper_823C53A8(KlungosDLC* dlc, float frameTime)
{
    KlungosDLCBoss* const boss = dlc->levelBoss;
    std::vector<KlungosDLCShot*>& shots = dlc->shots;
    for (auto it = shots.begin(); it != shots.end();)
    {
        KlungosDLCShot* const shot = *it;
        shot->Update(frameTime);
        bool hit = false;
        if (shot->x > static_cast<float>(dlc->screenWidth) + shot->speed + dlc->scrollX)
        {
        }
        else if (IsSolid(KlungosDLCLevel_GetTileAtPos(dlc->loadedLevel, D3DXVector2{shot->x, shot->y})))
        {
        }
        else if (boss && shot->x > static_cast<float>(static_cast<int32_t>(boss->x - boss->hitHalfWidth)) &&
                 shot->x < static_cast<float>(static_cast<int32_t>(boss->x + boss->hitHalfWidth)) &&
                 shot->y > static_cast<float>(static_cast<int32_t>(boss->y - boss->hitHalfHeight)) &&
                 shot->y < static_cast<float>(static_cast<int32_t>(boss->y + boss->hitHalfHeight)))
        {
            hit = true;
        }
        else
        {
            ++it;
            continue;
        }
        delete shot;
        it = shots.erase(it);
        if (!hit)
            continue;
        KlungosDLC_PlaySoundCue(dlc, &dlc->bossHitCue);
        boss->frameTicks = boss->ticksPerFrame - 2;
        KlungosDLCSprite_SetTexture(boss, boss->texture, boss->frameRects[2]);
        if (++boss->hitsTaken >= boss->hitsToDefeat && !boss->defeatState)
        {
            KlungosDLC_PlaySoundCue(dlc, &dlc->bossDefeatedCue);
            boss->defeatState = 1;
        }
        ++dlc->ship->loopBossHits;
    }
}

// 0x823C5740. Draws the game into its render texture, then that and the cabinet to the screen.
void KlungosDLC::vf1()
{
    // Port only: what's drawn from here on is on its way between two ticks.
    const float share = ticks.Share();
    const float scrolls[3] = {scrollX, nearBackgroundScroll, farBackgroundScroll};
    scrollX = Klungo_Between(scrollXBefore, scrollX, share);
    nearBackgroundScroll = Klungo_Between(nearBackgroundScrollBefore, nearBackgroundScroll, share);
    farBackgroundScroll = Klungo_Between(farBackgroundScrollBefore, farBackgroundScroll, share);
    D3DSurface* const savedTarget = renderDevice->renderTarget;
    if (savedTarget)
        D3DResource_AddRef(savedTarget);
    D3DDevice_SetRenderTarget(renderDevice, 0, gameTarget);
    KlungosDLCRenderer_SetScreenSize(renderer, kRenderWidth, kRenderHeight);
    const Matrix44 scroll = Translation(-static_cast<float>(static_cast<int32_t>(scrollX + 0.5f)), -8.0f, 0.0f);
    const Matrix44 nearLayer =
        Translation(-static_cast<float>(static_cast<int32_t>(nearBackgroundScroll + 0.5f) % kLayerWidth), 0.0f, 0.0f);
    const Matrix44 farLayer =
        Translation(-static_cast<float>(static_cast<int32_t>(farBackgroundScroll + 0.5f) % kLayerWidth), 0.0f, 0.0f);
    if (currentScreen != kDlcPlaying)
    {
        KlungosDLCRenderer_SetRenderState(renderer);
        Class82121B88_vf1_helper_823C23F0(renderer, menuBackdrop);
        Class82121B88_RestoreRenderState(renderer);
    }
    if (currentScreen == kDlcPlaying)
    {
        KlungosDLCRenderer_SetRenderState(renderer);
        Class82121B88_vf1_helper_823C23F0(renderer, backgroundLayers[0]);
        KlungosDLCRenderer_DrawSpriteWithMatrix(renderer, backgroundLayers[1], farLayer);
        KlungosDLCRenderer_DrawSpriteWithMatrix(renderer, backgroundLayers[2], nearLayer);
        Class82121B88_vf1_helper_823C9C20(loadedLevel, renderer, scroll);
        for (KlungosDLCShot* const shot : shots)
        {
            const KlungoShownSprite shown(shot, share);
            Class82121B88_shared_823C22E8(renderer, shot, scroll);
        }
        {
            const KlungoShownSprite shown(levelBoss, share);
            Class82121B88_shared_823C22E8(renderer, levelBoss, scroll);
        }
        {
            KlungosDLCShip* const player = ship;
            const KlungoShownSprite shown(player, share);
            SetPosition(player, static_cast<float>(static_cast<int32_t>(player->x + 0.5f)),
                        static_cast<float>(static_cast<int32_t>(player->y + 0.5f)));
            KlungosDLCRenderer_DrawSpriteChildrenFirst(renderer, player, scroll);
        }
        Class82121B88_vf1_helper_823C9AF0(loadedLevel, scroll);

        KlungosDLCBoss* const boss = levelBoss;
        if (currentMusic == &levelMusic && boss->defeatState == 0 && boss->y > 0.0f)
            Class82121B88_util_823C5250(this, &bossMusic);
        if (currentMusic == &bossMusic && boss->defeatState == 3)
            Class82121B88_util_823C5250(this, &levelMusic);
        KlungosDLCHealthBar* const bar = healthBar;
        // The Xbox also fades it out here, which is the tick's now.
        if (boss->defeatState == 0)
            bar->colour[3] = boss->opacity;
        std::memcpy(bar->fillSprite->colour, bar->colour, sizeof(bar->colour));
        const float beaten = std::min(static_cast<float>(boss->hitsTaken) / static_cast<float>(boss->hitsToDefeat), 1.0f);
        Class82121B88_util_823C2D90(bar, 1.0f - beaten);
        Class82121B88_vf1_helper_823C23F0(renderer, bar);
        Class82121B88_RestoreRenderState(renderer);
    }
    else if (currentScreen == kDlcCredits)
    {
        if (haveCreditsEnded)
            D3DDevice_Clear(renderDevice, 0, nullptr, 0xF, 0xFF000000, 0.0f, 0, false);
        KlungosDLCRenderer_SetRenderState(renderer);
        const KlungoShownSprite shown(ship, share);
        KlungosDLCRenderer_DrawSpriteChildrenFirst(renderer, ship, *Matrix4_GetIdentity());
        Class82121B88_RestoreRenderState(renderer);
    }
    else if (currentScreen == kDlcSplash)
    {
        KlungosDLCShip* const player = ship;
        KlungosDLCRenderer_SetRenderState(renderer);
        Class82121B88_vf1_helper_823C23F0(renderer, player);
        player->pilotRectIndex = kRectPilotCheer;
        KlungosDLCSprite_SetTexture(player->pilot, player->pilot->texture, spriteRects[kRectPilotCheer]);
        SetScale(player, 1.0f, 1.0f);
        SetPosition(player, static_cast<float>(screenWidth) * 0.175f, static_cast<float>(screenHeight) * 0.5f);
        KlungosDLCRenderer_DrawSpriteChildrenFirst(renderer, player, *Matrix4_GetIdentity());
        player->pilotRectIndex = kRectPilotCheer;
        KlungosDLCSprite_SetTexture(player->pilot, player->pilot->texture, spriteRects[kRectPilotCheer]);
        SetScale(player, -1.0f, 1.0f);
        SetPosition(player, static_cast<float>(screenWidth) * 0.825f, static_cast<float>(screenHeight) * 0.5f);
        KlungosDLCRenderer_DrawSpriteChildrenFirst(renderer, player, *Matrix4_GetIdentity());
        Class82121B88_RestoreRenderState(renderer);
    }
    D3DDevice_Resolve(renderDevice, 0, nullptr, gameTexture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    D3DDevice_SetRenderTarget(renderDevice, 0, savedTarget);
    PlaceCabinet(this);
    KlungosDLCRenderer_SetScreenSize(renderer, displayWidth, displayHeight);
    KlungosDLCRenderer_SetRenderState(renderer);
    D3DDevice_SetStateBit31(renderDevice, 0);
    Class82121B88_vf1_helper_823C23F0(renderer, gameSprite);
    D3DDevice_SetStateBit31(renderDevice, 1);
    Class82121B88_vf1_helper_823C23F0(renderer, cabinet);
    Class82121B88_RestoreRenderState(renderer);
    scrollX = scrolls[0];
    nearBackgroundScroll = scrolls[1];
    farBackgroundScroll = scrolls[2];
}

// 0x823C6238. Each state opens its scene and picks its music.
void KlungosDLC_SetState(KlungosDLC* dlc, int32_t state)
{
    dlc->requestedScreen = state;
    dlc->currentScreen = state;
    switch (state)
    {
    case kDlcSplash:
        dlc->haveCreditsEnded = 0;
        KlungosDLCShip_SetState(dlc->ship, kShipIdle);
        StopMusic(dlc);
        ShowScene(dlc, kSceneSplash);
        break;
    case kDlcMainMenu:
        dlc->haveCreditsEnded = 0;
        if (dlc->currentMusic != &dlc->menuMusic)
            Class82121B88_util_823C5250(dlc, &dlc->menuMusic);
        ShowScene(dlc, kSceneMainMenu);
        break;
    case kDlcLevelMenu:
        if (dlc->currentMusic != &dlc->menuMusic)
            Class82121B88_util_823C5250(dlc, &dlc->menuMusic);
        ShowScene(dlc, kSceneLevelMenu);
        break;
    case kDlcCredits:
        KlungosDLCShip_SetState(dlc->ship, kShipWalkFirst);
        Class82121B88_util_823C5250(dlc, &dlc->levelMusic);
        ShowScene(dlc, kSceneCredits);
        break;
    case kDlcPlaying:
    {
        Class82121B88_util_823C5250(dlc, &dlc->levelMusic);
        KlungosDLCShip_SetState(dlc->ship, kShipStarting);
        const float scroll = dlc->ship->x - 24.0f;
        dlc->scrollX = scroll;
        dlc->farBackgroundScroll = scroll * 0.125f;
        dlc->nearBackgroundScroll = scroll * 0.25f;
        dlc->scrollXBefore = dlc->scrollX;
        dlc->farBackgroundScrollBefore = dlc->farBackgroundScroll;
        dlc->nearBackgroundScrollBefore = dlc->nearBackgroundScroll;
        break;
    }
    case kDlcQuit:
        StopMusic(dlc);
        dlc->hasQuit = 1;
        break;
    default:
        break;
    }
}

// 0x823C63E8
void KlungosDLCLevelWon_c_vf6_callback(void*)
{
    g_klungosDLC->isDialogOpen = 0;
}

// 0x823C6400. After the last level come the credits; otherwise the level menu.
void KlungosDLC_AdvanceToNextLevel(KlungosDLC* dlc)
{
    const int32_t next = dlc->currentLevel + 1;
    if (next >= kLevels)
    {
        KlungosDLC_LoadLevel(dlc, 0);
        dlc->requestedScreen = kDlcCredits;
        dlc->currentScreen = kDlcCredits;
        KlungosDLCShip_SetState(dlc->ship, kShipWalkFirst);
        Class82121B88_util_823C5250(dlc, &dlc->levelMusic);
        ShowScene(dlc, kSceneCredits);
        return;
    }
    KlungosDLC_LoadLevel(dlc, next);
    dlc->requestedScreen = kDlcLevelMenu;
    dlc->currentScreen = kDlcLevelMenu;
    if (dlc->currentMusic != &dlc->menuMusic)
        Class82121B88_util_823C5250(dlc, &dlc->menuMusic);
    ShowScene(dlc, kSceneLevelMenu);
}

// 0x823C64C0. A newly won level opens the next; the last one awards the achievement. Then the won dialog.
void KlungosDLCLevelWon_c_AwardLevelProgress(KlungosDLC* dlc)
{
    Profile* const player = dlc->playerSlot == kSharedSlot ? g_session.players[0] : Profile_FindLocal(dlc->playerSlot);
    const bool last = dlc->currentLevel == kLevels - 1;
    if (dlc->currentLevel + 2 > dlc->openLevelCount)
    {
        ++dlc->openLevelCount;
        Player_SetFlag(player, 0, static_cast<uint32_t>(dlc->currentLevel) + kFirstLevelFlag + 1, true);
        if (last)
        {
            Player_SetFlag(player, 0, kFlagAllWon, true);
            Player_AwardAchievement(g_session.players[0], kAchievementAllWon);
        }
    }
    dlc->isDialogOpen = 1;
    Common_util_823F0890(g_uiWorld->level->dialogQueue, last ? &dlc->gameWonDialog : &dlc->levelWonDialog, nullptr, player, "", 1,
                         KlungosDLCLevelWon_c_vf6_callback, 0, nullptr, 0, 0, 0, 0);
}

// Part of 0x823C65C8, whose every frame is one of these.
static void KlungosDLC_Tick(KlungosDLC* dlc)
{
    KlungosDLCShip* const ship = dlc->ship;
    if (dlc->currentScreen == kDlcCredits || dlc->currentScreen == kDlcSplash)
        ship->Update(kXboxFrameTime);
    if (dlc->currentScreen != kDlcPlaying)
        return;
    KlungosDLCLevel* const loadedLevel = dlc->loadedLevel;
    const int32_t previous = ship->state;
    ship->Update(kXboxFrameTime);
    dlc->levelBoss->Update(kXboxFrameTime);
    if (ship->state == kShipFlying)
    {
        const float scroll =
            std::min(dlc->scrollX + ship->flySpeed, static_cast<float>(loadedLevel->width - dlc->screenWidth));
        const float moved = scroll - dlc->scrollX;
        dlc->scrollX = scroll;
        dlc->farBackgroundScroll += moved * 0.25f;
        dlc->nearBackgroundScroll += moved * 0.5f;
    }
    Class82121B88_vf0_helper_823C53A8(dlc, kXboxFrameTime);
    Class82121B88_vf0_helper_823CB038(loadedLevel);
    Class82121B88_vf0_helper_823CAF00(loadedLevel, kXboxFrameTime);
    Class82121B88_vf0_helper_823CA868(loadedLevel, kXboxFrameTime);
    if (dlc->levelBoss->defeatState != 0)
        dlc->healthBar->colour[3] = std::max(dlc->healthBar->colour[3] - 0.05f, 0.0f);
    const int32_t current = ship->state;
    if (current == previous)
        return;
    if (current == kShipWinning)
    {
        ShowScene(dlc, kSceneLevelWon);
    }
    else if (current == kShipDead)
    {
        dlc->requestedScreen = kDlcLevelMenu;
        dlc->currentScreen = kDlcLevelMenu;
        if (dlc->currentMusic != &dlc->menuMusic)
            Class82121B88_util_823C5250(dlc, &dlc->menuMusic);
        ShowScene(dlc, kSceneLevelMenu);
    }
}

// 0x823C65C8. Start, a lost controller or the storage box pauses the game; otherwise it runs a frame.
void KlungosDLC::Update(float frameTime)
{
    Class82121B88_UpdatePadStates(this);
    if (!isPaused && currentScreen == kDlcPlaying && !isDialogOpen)
    {
        const int32_t shipState = ship->state;
        if (shipState != kShipWon && shipState != kShipOverlays && shipState != kShipWinning &&
            (Pressed(PlayerPad(this), kButtonStart) || !(g_connectedPads & (1u << playerSlot)) ||
             g_storageBoxState == kStorageBoxUp))
        {
            isPaused = 1;
            KlungosDLC_PlaySoundCue(this, &pressCue);
            if (currentMusic && !EntitySceneControlBanjoXKlungosArcade_util_82B48A08(musicEmitter.emitter))
                Audio_PauseSound(musicEmitter.emitter, true);
            ShowScene(this, kScenePaused);
        }
    }
    if (isPaused)
    {
        ForgetPresses(this);
        return;
    }
    Class82121B88_vf0_helper_823C52A8(this);
    if (requestedScreen != currentScreen)
        KlungosDLC_SetState(this, requestedScreen);
    for (int32_t due = ticks.Advance(frameTime); due > 0; --due)
    {
        NotePlaces(this);
        KlungosDLC_Tick(this);
        ForgetPresses(this);
    }
}

// 0x823C68A8
KlungosDLC::~KlungosDLC()
{
    DeleteAll(shots);
    delete healthBar;
    healthBar = nullptr;
    delete levelBoss;
    levelBoss = nullptr;
    delete ship;
    ship = nullptr;
    delete loadedLevel;
    loadedLevel = nullptr;
    for (KlungosDLCSprite*& tile : tileSprites)
    {
        delete tile;
        tile = nullptr;
    }
    for (KlungosDLCSprite*& layer : backgroundLayers)
    {
        delete layer;
        layer = nullptr;
    }
    delete cabinet;
    cabinet = nullptr;
    delete menuBackdrop;
    menuBackdrop = nullptr;
    delete gameSprite;
    gameSprite = nullptr;
    delete renderer;
    if (gameTarget)
        D3DResource_Release(gameTarget);
    if (gameTexture)
        D3DResource_Release(gameTexture);
    Common_util_8239F790(&musicEmitter, true, 0);
    Common_util_8239F790(&jingleEmitter, true, 0);
    g_klungosDLC = nullptr;
}

// 0x823C6B88
KlungosDLCShip::KlungosDLCShip(KlungosDLC* dlc) : KlungosDLCSprite(dlc->spriteSheet, dlc->spriteRects[kRectShip], nullptr)
{
    dlcGame = dlc;
    flySpeed = 0.0f;
    gravity = 0.35f;
    speedX = 0.0f;
    speedY = 0.0f;
    canJump = 0;
    jumpSpeed = -7.3f;
    frameTicks = 0;
    stickSpeed = 6.0f;
    ticksPerFrame = 6;
    deathSpeedY = -4.0f;
    firstFrame = kRectShip;
    unk14C = 4.0f;
    animationFrame = 0;
    walkSpeed = 3.0f;
    walkFrame = 0;
    walkDelayTicks = 0;
    walkDelay = 85;
    walkFrameTicks = 0;
    ticksPerWalkFrame = 2;
    walkFrameCount = 12;
    loopIndex = -1;
    loopBossHits = 0;
    gravityDirection = 1;
    mode = 0;
    state = kShipIdle;
    pilot = new KlungosDLCSprite(dlc->spriteSheet, dlc->spriteRects[kRectPilot], this);
    pilotRectIndex = kRectPilot;
    KlungosDLCSprite_SetTexture(pilot, dlc->spriteSheet, dlc->spriteRects[kRectPilot]);
    KlungosDLCShip_SetFrame(this, animationFrame + firstFrame);
    SetPosition(this, 16.0f, 16.0f);
    halfFrameWidth = (textureRect.x2 - textureRect.x1) >> 1;
    SetScale(this, 1.0f, 1.0f);
    KlungosDLCShip_SetState(this, kShipIdle);
}

// 0x823C6D30 is KlungosDLCShip's deleting dtor: KlungosDLCSprite's body, then Mem_Free.

// 0x823C6D88. Shows a frame of the sheet, centred, and moves the pilot to its seat in it.
void KlungosDLCShip_SetFrame(KlungosDLCShip* player, int32_t frame)
{
    const D3DRect rect = player->dlcGame->spriteRects[frame];
    KlungosDLCSprite_SetTexture(player, player->texture, rect);
    const float width = static_cast<float>(rect.x2 - rect.x1);
    const float height = static_cast<float>(rect.y2 - rect.y1);
    const D3DXVector2 pivot = {width * 0.5f, height * 0.5f};
    KlungosDLCSprite_SetPivot(player, &pivot);
    player->halfWidth = width * 0.25f;
    player->halfHeight = height * 0.5f;
    float x = 0.0f;
    float y = 0.0f;
    switch (frame)
    {
    case 98:
        x = -6.0f;
        y = -23.0f;
        break;
    case 99:
        x = -6.0f;
        y = -22.0f;
        break;
    case 100:
        x = -6.0f;
        y = -25.0f;
        break;
    case 101:
        x = -6.0f;
        y = -24.0f;
        break;
    case 102:
    case 103:
        x = 2.0f;
        y = -20.0f;
        break;
    default:
        break;
    }
    SetPosition(player->pilot, x, y);
}

// 0x823C6F58. The ship's three modes: its frames and speed.
void KlungosDLCShip_util_helper(KlungosDLCShip* player, int32_t mode)
{
    player->mode = mode;
    switch (mode)
    {
    case 0:
        player->firstFrame = 98;
        player->flySpeed = 4.0f;
        KlungosDLCShip_SetFrame(player, player->animationFrame + 98);
        break;
    case 1:
        player->firstFrame = 100;
        player->flySpeed = 6.0f;
        KlungosDLCShip_SetFrame(player, player->animationFrame + 100);
        break;
    case 2:
        player->firstFrame = 102;
        player->flySpeed = 8.0f;
        KlungosDLCShip_SetFrame(player, player->animationFrame + 102);
        break;
    default:
        break;
    }
}

// 0x823C6FE8
void KlungosDLCShip_SetState(KlungosDLCShip* player, int32_t state)
{
    KlungosDLC* const dlc = player->dlcGame;
    player->state = state;
    // Port only: these put it somewhere else, or stop it.
    if (state == kShipStarting || (state >= kShipWalkFirst && state <= kShipCreditsEnd) || state == kShipOverlays)
        player->before.isKnown = false;
    if (state == kShipOverlays)
    {
        if (!dlc->world)
            return;
        Common_util_8239F790(&dlc->musicEmitter, true, 1);
        dlc->currentMusic = nullptr;
    }
    if (state == kShipIdle)
    {
        player->rotationAngle = 0.0f;
        player->transformChanged = 1;
        player->pilot->isVisible = 1;
        const Profile* const owner = g_session.players[0];
        const int32_t mode = HasFlag(owner, kFlagAwardFound) && HasFlag(owner, kFlagAllWon) ? 2 : 0;
        KlungosDLCShip_util_helper(player, mode);
    }
    if (state == kShipStarting)
    {
        player->rotationAngle = 0.0f;
        player->transformChanged = 1;
        player->pilot->isVisible = 1;
        KlungosDLCLevel* const level = dlc->loadedLevel;
        player->flySpeed = 4.0f;
        player->mode = 0;
        player->firstFrame = 98;
        KlungosDLCShip_SetFrame(player, player->animationFrame + 98);
        if (level)
        {
            float x = static_cast<float>(level->tileWidth * level->startColumn) + 16.0f;
            const float y = static_cast<float>(level->tileHeight * level->startRow) + 16.0f;
            if (!(x > 24.0f))
                x = 24.0f;
            player->y = y;
            player->x = x;
        }
        else
        {
            player->y = -32.0f;
            player->x = 24.0f;
        }
        player->transformChanged = 1;
        SetScale(player, 1.0f, 1.0f);
        player->speedX = 0.0f;
        player->speedY = 0.0f;
        player->flySpeed = 0.0f;
        player->canJump = 0;
        player->gravityDirection = 1;
        KlungosDLCBoss* const boss = dlc->levelBoss;
        if (!boss)
            return;
        KlungosDLCShip_util_823C30C0(boss);
        KlungosDLCBoss_ApplyTimelineEvents(boss, 0.0f, player->x + 246.0f);
        SetPosition(boss, player->x + 246.0f, -40.0f);
        boss->before.isKnown = false;
    }
    if (state == kShipDying)
    {
        KlungosDLC_PlaySoundCue(dlc, &dlc->dyingCue);
        StopMusic(dlc);
        PlayOn(dlc, &dlc->jingleEmitter, &dlc->gameOverCue, 1.0f);
        player->scaleX = 1.0f;
        player->scaleY = static_cast<float>(-player->gravityDirection);
        player->transformChanged = 1;
        player->speedX = 0.0f;
        player->speedY = player->deathSpeedY * static_cast<float>(player->gravityDirection);
    }
    if (state >= kShipWalkFirst && state <= kShipCreditsEnd)
    {
        KlungosDLCSprite* const pilot = player->pilot;
        pilot->isVisible = 1;
        player->pilotRectIndex = state + 99;
        KlungosDLCSprite_SetTexture(pilot, pilot->texture, dlc->spriteRects[state + 99]);
        player->rotationAngle = 0.0f;
        player->transformChanged = 1;
        player->walkFrame = 0;
        player->walkFrameTicks = 0;
        player->walkDelayTicks = 0;
    }
    const float right = static_cast<float>(dlc->screenWidth) + 32.0f;
    const float height = static_cast<float>(dlc->screenHeight);
    if (state == 6)
    {
        player->walkSpeed = -2.0f;
        player->walkDelayTicks -= 15;
        SetPosition(player, right, height * 0.5f);
        SetScale(player, -1.0f, 1.0f);
        KlungosDLCShip_SetFrame(player, 98);
        player->rotationAngle = 0.0f;
        player->firstFrame = 98;
        player->transformChanged = 1;
    }
    if (state == 7)
    {
        player->walkSpeed = 4.0f;
        SetPosition(player, -32.0f, 206.0f);
        SetScale(player, 1.0f, 1.0f);
        player->firstFrame = 100;
        KlungosDLCShip_SetFrame(player, 100);
    }
    if (state == 8)
    {
        KlungosDLCSprite* const pilot = player->pilot;
        player->pilotRectIndex = kRectPilotUpsideDown;
        KlungosDLCSprite_SetTexture(pilot, pilot->texture, dlc->spriteRects[kRectPilotUpsideDown]);
        player->walkSpeed = -4.0f;
        SetPosition(player, right, 34.0f);
        SetScale(player, -1.0f, -1.0f);
        player->firstFrame = 100;
        KlungosDLCShip_SetFrame(player, 100);
    }
    if (state == 9)
    {
        player->walkSpeed = 1.5f;
        SetPosition(player, -32.0f, height * 0.5f);
        SetScale(player, -1.0f, 1.0f);
        player->firstFrame = 98;
        KlungosDLCShip_SetFrame(player, 98);
    }
    if (state == 10)
    {
        player->walkSpeed = -6.0f;
        SetPosition(player, right, height * 0.8f);
        SetScale(player, -1.0f, -1.0f);
        player->firstFrame = 102;
        KlungosDLCShip_SetFrame(player, 102);
    }
    if (state == 11)
    {
        player->walkSpeed = 6.0f;
        SetPosition(player, -32.0f, height * 0.2f);
        SetScale(player, 1.0f, 1.0f);
        player->firstFrame = 102;
        KlungosDLCShip_SetFrame(player, 102);
    }
    if (state == kShipWalkLast)
    {
        player->walkSpeed = -1.5f;
        SetPosition(player, right, height * 0.5f);
        SetScale(player, -1.0f, 1.0f);
        player->firstFrame = 98;
        KlungosDLCShip_SetFrame(player, 98);
    }
    if (state == kShipCreditsEnd)
    {
        player->walkSpeed = 3.0f;
        player->pilot->isVisible = 0;
        SetPosition(player, -32.0f, height * 0.5f);
        SetScale(player, 1.0f, 1.0f);
        KlungosDLCShip_SetFrame(player, kRectWalk);
    }
    if (state == kShipWinning)
    {
        StopMusic(dlc);
        PlayOn(dlc, &dlc->jingleEmitter, &dlc->levelWonCue, 1.0f);
    }
}

// 0x823C7688. The credits' end: walks across, cycling the walk frames along the sheet.
void KlungosDLCShip_vf1_helper(KlungosDLCShip* player)
{
    if (++player->walkFrameTicks > player->ticksPerWalkFrame)
    {
        player->walkFrameTicks = 0;
        player->walkFrame = (player->walkFrame + 1) % player->walkFrameCount;
    }
    D3DRect rect = player->dlcGame->spriteRects[kRectWalk];
    const int32_t width = rect.x2 - rect.x1;
    rect.x1 += player->walkFrame * width;
    rect.x2 += player->walkFrame * width;
    KlungosDLCSprite_SetTexture(player, player->texture, rect);
    player->x += player->walkSpeed;
    player->transformChanged = 1;
}

// 0x823C7770. A credits pass across the screen; off its far side the next one starts.
void KlungosDLCShip_vf1_helper_823C7770(KlungosDLCShip* player)
{
    player->x += player->walkSpeed;
    player->transformChanged = 1;
    if (player->state == kShipWalkLast)
    {
        KlungosDLCShip_SetFrame(player, 98);
        player->rotationAngle += 0.05f;
        player->transformChanged = 1;
        player->frameTicks = 0;
    }
    if (player->state == 9)
    {
        KlungosDLCShip_SetFrame(player, 98);
        player->rotationAngle -= 0.05f;
        player->transformChanged = 1;
        player->frameTicks = 0;
    }
    if (player->x < -33.0f || player->x > static_cast<float>(player->dlcGame->screenWidth + 33))
    {
        KlungosDLCShip_SetState(player, player->state + 1);
        if (player->state == kShipCreditsEnd)
            KlungosDLCShip_SetState(player, kShipIdle);
    }
}

// 0x823C7878. Flying: the mode tiles, steering or jumping, shooting, and dying or winning.
void KlungosDLCShip_vf1_helper_823C7878(KlungosDLCShip* player)
{
    KlungosDLC* const dlc = player->dlcGame;
    KlungosDLCLevel* const level = dlc->loadedLevel;
    if (player->flySpeed == 0.0f && player->state != kShipStarting)
        player->flySpeed = 4.0f;
    const KlungosDLCPad* const pad = PlayerPad(dlc);
    const bool shoot = PressedSinceTick(pad, kButtonX);
    const bool jump = PressedSinceTick(pad, kButtonA);
    player->speedX = player->flySpeed;
    const int32_t column = static_cast<int32_t>(player->x / static_cast<float>(level->tileHeight));
    if (player->mode == 1)
    {
        for (int32_t row = 0; row < level->rowCount; ++row)
        {
            const int32_t tile = static_cast<int8_t>(level->tiles[level->columnCount * row + column]);
            if (tile == 9 || tile == 10)
            {
                KlungosDLC_PlaySoundCue(dlc, &dlc->normalModeCue);
                player->flySpeed = 4.0f;
                player->mode = 0;
                player->firstFrame = 98;
                KlungosDLCShip_SetFrame(player, player->animationFrame + 98);
            }
        }
    }
    if (player->mode == 2)
    {
        for (int32_t row = 0; row < level->rowCount; ++row)
        {
            const int32_t tile = static_cast<int8_t>(level->tiles[level->columnCount * row + column]);
            if (tile == 11 || tile == 12)
            {
                KlungosDLC_PlaySoundCue(dlc, &dlc->normalModeCue);
                player->flySpeed = 4.0f;
                player->mode = 0;
                player->firstFrame = 98;
                KlungosDLCShip_SetFrame(player, player->animationFrame + 98);
            }
        }
    }
    if (player->mode == 2)
    {
        const int32_t stick = pad->currentSample.leftStickY;
        float y = 0.0f;
        if (stick > 0)
            y = stick < 7849 ? 0.0f : static_cast<float>(stick) * (1.0f / 32767.0f);
        else
            y = stick > -7849 ? 0.0f : static_cast<float>(stick) * (1.0f / 32768.0f);
        player->speedY = -(player->stickSpeed * y);
    }
    else if (jump && player->canJump)
    {
        KlungosDLC_PlaySoundCue(dlc, &dlc->jumpCue);
        player->canJump = 0;
        player->speedY = static_cast<float>(player->gravityDirection) * player->jumpSpeed;
    }
    if (shoot && dlc->shots.size() < dlc->maxShots)
    {
        KlungosDLC_PlaySoundCue(dlc, &dlc->shotCue);
        float x = 16.0f;
        float y = 16.0f;
        const int32_t frame = player->animationFrame + player->firstFrame;
        if (player->mode == 2)
            x = 27.0f;
        else if (player->mode == 1)
            y = frame == 101 ? 16.0f : 15.0f;
        else if (player->mode == 0 && frame == 99)
            y = 17.0f;
        y *= static_cast<float>(player->gravityDirection);
        KlungosDLCShot* const shot = new KlungosDLCShot(dlc->spriteSheet, dlc->spriteRects[kRectShot], nullptr);
        SetPosition(shot, player->x + x, player->y + y);
        shot->speed = player->flySpeed + 10.0f;
        shot->dlcGame = dlc;
        dlc->shots.push_back(shot);
    }
    if (player->x - static_cast<float>(player->halfFrameWidth) < dlc->scrollX)
    {
        KlungosDLCShip_SetState(player, kShipDying);
    }
    else if (player->mode != 2 &&
             ((player->gravityDirection == 1 && player->y + player->halfHeight > static_cast<float>(level->height)) ||
              (player->gravityDirection == -1 && player->y - player->halfHeight < 0.0f)))
    {
        KlungosDLCShip_SetState(player, kShipDying);
    }
    else if (player->x - player->pivotX >= static_cast<float>(level->width - dlc->screenWidth))
    {
        KlungosDLCShip_SetState(player, kShipWinning);
    }
}

// 0x823C7EC8. Once fallen off the level and the sound is done, the ship is dead.
void KlungosDLCShip_vf1_helper_823C7EC8(KlungosDLCShip* player)
{
    KlungosDLC* const dlc = player->dlcGame;
    const KlungosDLCLevel* const level = dlc->loadedLevel;
    if (player->gravityDirection == 1 && player->y - player->halfHeight > static_cast<float>(level->height) &&
        !AudioEmitter_IsPlaying(&dlc->jingleEmitter))
    {
        KlungosDLCShip_SetState(player, kShipDead);
    }
    if (player->gravityDirection == -1 && player->halfHeight + player->y < 0.0f && !AudioEmitter_IsPlaying(&dlc->jingleEmitter))
        KlungosDLCShip_SetState(player, kShipDead);
}

// 0x823C7F90. Animates, applies gravity and moves through the level; the level's loops wrap it back.
void KlungosDLCShip_vf1_helper_823C7F90(KlungosDLCShip* player)
{
    KlungosDLC* const dlc = player->dlcGame;
    if (++player->frameTicks >= player->ticksPerFrame)
    {
        player->frameTicks %= player->ticksPerFrame;
        if (++player->animationFrame > 1)
            player->animationFrame = 0;
        KlungosDLCShip_SetFrame(player, player->firstFrame + player->animationFrame);
    }
    const int32_t state = player->state;
    if (state == kShipIdle || (state >= kShipWalkFirst && state <= kShipCreditsEnd))
        return;
    if (player->mode != 2 || state == kShipDying)
        player->speedY += static_cast<float>(player->gravityDirection) * player->gravity;
    KlungosDLCLevel* const level = dlc->loadedLevel;
    if (!level)
        return;
    const float x = player->x;
    const float y = player->y;
    bool floor = false;
    bool ceiling = false;
    if (player->state != kShipDying)
    {
        D3DXVector2 moved;
        KlungosDLCShip_vf1_helper_823CA1F0(level, D3DXVector2{x, y}, D3DXVector2{player->halfWidth, player->halfHeight},
                                          D3DXVector2{player->speedX, player->speedY}, &moved, &floor, &ceiling);
        if (player->state == kShipStarting && floor)
            player->state = kShipFlying;
        player->speedX = moved.x > 0.0f ? moved.x : 0.0f;
        if (player->speedY >= 0.0f || moved.y >= player->speedY)
            player->speedY = moved.y;
    }
    float nextX = x + player->speedX;
    float nextY = y + player->speedY;
    if (player->loopIndex != -1)
    {
        const KlungosDLCLevel_Loop loop = level->loops[player->loopIndex];
        KlungosDLCBoss* const boss = dlc->levelBoss;
        const bool hold = player->loopIndex == static_cast<int32_t>(level->loops.size()) - 1 && boss->defeatState == 0;
        if (player->loopBossHits >= loop.bossHitsToLeave && !hold)
        {
            ++player->loopIndex;
            player->loopBossHits -= loop.bossHitsToLeave;
            if (player->loopIndex >= static_cast<int32_t>(level->loops.size()))
                player->loopIndex = -1;
            if (boss->x >= loop.endX)
                KlungosDLCBoss_ApplyTimelineEvents(boss, loop.endX, boss->x);
        }
        else if (nextX > loop.endX)
        {
            const float length = loop.endX - loop.startX;
            ShiftBack(boss, length);
            nextX -= length;
            player->before.x -= length;
            dlc->scrollX -= length;
            dlc->scrollXBefore -= length;
            for (KlungosDLCBlob* const blob : level->blobs)
            {
                if (blob->isFromBoss)
                    ShiftBack(blob, length);
            }
            for (KlungosDLCShot* const shot : dlc->shots)
                ShiftBack(shot, length);
        }
    }
    if (player->mode == 2 && player->state != kShipDying && player->state != kShipDead)
    {
        const float top = player->gravityDirection == 1 ? 0.0f : 18.0f;
        if (nextY < top)
        {
            nextY = top;
            if (player->speedY < 0.0f)
                player->speedY = 0.0f;
        }
        const float bottom = static_cast<float>(level->height) + (player->gravityDirection == 1 ? -18.0f : 0.0f);
        if (nextY > bottom)
        {
            nextY = bottom;
            if (player->speedY > 0.0f)
                player->speedY = 0.0f;
        }
    }
    SetPosition(player, nextX, nextY);
    if ((floor && player->gravityDirection == 1) || (ceiling && player->gravityDirection == -1))
    {
        if (player->state != kShipCreditsJump)
            player->canJump = 1;
        if (player->state == kShipStarting)
            KlungosDLCShip_SetState(player, kShipFlying);
        player->speedY = 0.0f;
    }
    else
    {
        player->canJump = 0;
        if (ceiling)
            player->speedY = 0.0f;
    }
}

// 0x823C8508
void KlungosDLCShip::Update(float)
{
    KlungosDLC* const dlc = dlcGame;
    switch (state)
    {
    case kShipFlying:
        KlungosDLCShip_vf1_helper_823C7878(this);
        break;
    case kShipDying:
        KlungosDLCShip_vf1_helper_823C7EC8(this);
        break;
    case kShipWinning:
        ++frameTicks;
        speedX = flySpeed * 2.0f;
        if (x - halfWidth > static_cast<float>(dlc->loadedLevel->width) && !AudioEmitter_IsPlaying(&dlc->jingleEmitter))
            KlungosDLCShip_SetState(this, kShipWon);
        break;
    case kShipCreditsJump:
        if (PressedSinceTick(PlayerPad(dlc), kButtonA) && canJump)
        {
            KlungosDLC_PlaySoundCue(dlc, &dlc->jumpCue);
            speedY = jumpSpeed;
            canJump = 0;
        }
        break;
    case kShipCreditsEnd:
        KlungosDLCShip_vf1_helper(this);
        return;
    case kShipOverlays:
        return;
    default:
        break;
    }
    if (state >= kShipWalkFirst && state <= kShipWalkLast && ++walkDelayTicks > walkDelay)
        KlungosDLCShip_vf1_helper_823C7770(this);
    KlungosDLCShip_vf1_helper_823C7F90(this);
}

// 0x823C86A8
KlungosDLCLevel::KlungosDLCLevel(KlungosDLC* dlc, const int32_t* data)
    : dlcGame(dlc), startColumn(0), startRow(-1), width(0), height(0), columnCount(0), rowCount(0), tileWidth(32), tileHeight(32), tiles(nullptr)
{
    KlungosDLCLevelWon_util_helper_823C8798(this, data);
}

// 0x823C8798. The map is columns, rows, then a tile number each, row by row: the tiles, the start, blobs,
// pickups and decorations first, then column by column the boss's events and the level's loops.
void KlungosDLCLevelWon_util_helper_823C8798(KlungosDLCLevel* level, const int32_t* data)
{
    KlungosDLC* const dlc = level->dlcGame;
    const D3DRect* const rects = dlc->spriteRects;
    const int32_t columns = data[0];
    const int32_t rows = data[1];
    const int32_t* const tiles = data + 2;
    level->tiles = new uint8_t[static_cast<size_t>(columns * rows)]();
    const float tileWidth = static_cast<float>(level->tileWidth);
    const float tileHeight = static_cast<float>(level->tileHeight);
    for (int32_t row = 0; row < rows; ++row)
    {
        for (int32_t column = 0; column < columns; ++column)
        {
            int32_t tile = tiles[row * columns + column];
            const bool odd = (column + row) % 2 != 0;
            const D3DXVector2 centre = {(static_cast<float>(column) + 0.5f) * tileWidth,
                                        (static_cast<float>(row) + 0.5f) * tileHeight};
            if (tile >= 1 && tile <= 12)
            {
                uint8_t& cell = level->tiles[row * columns + column];
                cell = static_cast<uint8_t>(tile);
                if (tile <= 3 && odd)
                    cell += 76;
            }
            else if (tile == 35)
            {
                if (column >= level->startColumn)
                {
                    level->startColumn = column;
                    level->startRow = row;
                }
            }
            else if (tile >= 19 && tile <= 22)
            {
                const bool down = tile == 19 || tile == 21;
                const int32_t kind = tile == 21 || tile == 22 ? 0 : 1;
                const D3DRect hit = rects[down ? kRectBlobDown : kRectBlobUp];
                KlungosDLCBlob* const blob = new KlungosDLCBlob(dlc, centre, rects[tile], rects[tile], rects[tile], hit,
                                                              hit, hit, down ? 1 : -1, kind);
                if (down)
                    level->blobs.insert(level->blobs.begin(), blob);
                else
                    level->blobs.push_back(blob);
            }
            else if (tile >= 27 && tile <= 34)
            {
                struct Pair
                {
                    int32_t tileA;
                    int32_t tileB;
                    int32_t kindA;
                    int32_t kindB;
                };
                static constexpr Pair kPairs[] = {
                    {19, 19, 1, 1}, {21, 21, 0, 0}, {19, 21, 1, 0}, {21, 19, 0, 1},
                    {20, 20, 1, 1}, {22, 22, 0, 0}, {22, 20, 0, 1}, {20, 22, 1, 0},
                };
                const Pair& pair = kPairs[tile - 27];
                const bool down = tile < 31;
                const D3DRect hit = rects[down ? kRectBlobDown : kRectBlobUp];
                const float x = centre.x;
                const D3DXVector2 upper = {x, (static_cast<float>(row) + 0.3333f) * tileHeight};
                const D3DXVector2 lower = {x, (static_cast<float>(row) + 0.6666f) * tileHeight};
                const D3DRect a = rects[pair.tileA];
                const D3DRect b = rects[pair.tileB];
                KlungosDLCBlob* const first =
                    new KlungosDLCBlob(dlc, upper, a, a, a, hit, hit, hit, down ? 1 : -1, pair.kindA);
                KlungosDLCBlob* const second =
                    new KlungosDLCBlob(dlc, lower, b, b, b, hit, hit, hit, down ? 1 : -1, pair.kindB);
                if (down)
                {
                    level->blobs.insert(level->blobs.begin(), first);
                    level->blobs.insert(level->blobs.begin(), second);
                }
                else
                {
                    level->blobs.push_back(first);
                    level->blobs.push_back(second);
                }
            }
            else if (tile >= 23 && tile <= 26)
            {
                const int32_t base = tile == 23 || tile == 24 ? kRectBlobFirst : kRectBlobOther;
                const int32_t kind = tile == 25 || tile == 26 ? 0 : 1;
                KlungosDLCBlob* const blob = new KlungosDLCBlob(
                    dlc, centre, rects[base], rects[base + 1], rects[base + 2], rects[kRectBlobHit],
                    rects[kRectBlobHit + 1], rects[kRectBlobHit + 2], 0, kind);
                blob->scaleX = 1.0f;
                blob->scaleY = tile == 23 || tile == 25 ? 1.0f : -1.0f;
                blob->transformChanged = 1;
                if (blob->scaleY == -1.0f)
                    blob->isUpsideDown = 1;
                level->blobs.push_back(blob);
            }
            else if (tile >= 13 && tile <= 18)
            {
                D3DXVector2 position = centre;
                if (tile == 17)
                    position.y += 13.0f;
                else if (tile == 18)
                    position.y -= 13.0f;
                level->pickups.push_back(new KlungosDLCPickup(dlc->spriteSheet, rects[tile], position, tile - 13));
            }
            else if (tile >= 73 && tile <= 76)
            {
                if (tile == 73)
                {
                    level->pickups.push_back(new KlungosDLCPickup(dlc->spriteSheet, rects[0], centre, 6));
                    tile = 74;
                }
                int32_t rect = tile - 73;
                if (odd)
                    rect += 76;
                KlungosDLCSprite* const decoration = new KlungosDLCSprite(dlc->spriteSheet, rects[rect], nullptr);
                SetPosition(decoration, static_cast<float>(column) * tileWidth, static_cast<float>(row) * tileHeight);
                const D3DXVector2 corner = {0.0f, 0.0f};
                KlungosDLCSprite_SetPivot(decoration, &corner);
                level->decorations.push_back(decoration);
            }
        }
    }

    float loopStart = -1.0f;
    float loopEnd = -1.0f;
    int32_t loopCount = -1;
    int32_t totalHits = 0;
    for (int32_t column = 0; column < columns; ++column)
    {
        const float x = (static_cast<float>(column) + 0.5f) * tileWidth;
        for (int32_t row = 0; row < rows; ++row)
        {
            const int32_t tile = tiles[row * columns + column];
            const int32_t middle = static_cast<int32_t>((static_cast<float>(row) + 0.5f) * tileHeight);
            if (tile == 48)
                level->bossEvents.push_back({x, 0, middle});
            else if (tile == 49)
                level->bossEvents.push_back({x, 0, row * level->tileHeight});
            else if (tile == 50)
                level->bossEvents.push_back({x, 1, middle});
            else if (tile == 51)
                level->bossEvents.push_back({x, 1, (row + 1) * level->tileHeight});
            else if (tile >= 52 && tile <= 56)
                level->bossEvents.push_back({x, 2, tile - 52});
            else if (tile >= 57 && tile <= 61)
                level->bossEvents.push_back({x, 3, tile - 57});
            else if (tile >= 63 && tile <= 71)
                level->bossEvents.push_back({x, 4, tile - 63});
            else if (tile == 36)
            {
                if (loopStart == -1.0f)
                    loopStart = x;
                else
                    loopEnd = x;
            }
            else if (tile >= 37 && tile <= 46)
            {
                loopCount = tile - 37;
            }
            if (loopStart != -1.0f && loopEnd != -1.0f && loopCount != -1)
            {
                totalHits += loopCount;
                level->loops.push_back({loopStart, loopEnd, loopCount});
                loopStart = -1.0f;
                loopEnd = -1.0f;
                loopCount = -1;
            }
        }
    }

    KlungosDLCShip* const player = dlc->ship;
    player->loopIndex = -1;
    const float start = (static_cast<float>(level->startColumn) + 0.5f) * tileWidth;
    for (size_t i = 0; i < level->loops.size(); ++i)
    {
        if (level->loops[i].endX >= start)
        {
            player->loopIndex = static_cast<int32_t>(i);
            break;
        }
    }
    dlc->levelBoss->hitsToDefeat = totalHits;
    level->columnCount = columns;
    level->rowCount = rows;
    level->height = level->tileHeight * rows;
    level->width = level->tileWidth * columns;
}

// 0x823C9AF0
void Class82121B88_vf1_helper_823C9AF0(KlungosDLCLevel* level, Matrix44 view)
{
    for (KlungosDLCSprite* const decoration : level->decorations)
        KlungosDLCRenderer_DrawSpriteWithMatrix(level->dlcGame->renderer, decoration, view);
}

// 0x823C9C20. The tiles on screen, the pickups, the blobs not far ahead, and the bursts.
void Class82121B88_vf1_helper_823C9C20(KlungosDLCLevel* level, KlungosDLCRenderer* renderer, Matrix44 view)
{
    KlungosDLC* const dlc = level->dlcGame;
    const int32_t firstColumn = static_cast<int32_t>(dlc->scrollX / static_cast<float>(level->tileWidth));
    const int32_t endColumn = std::min(dlc->screenWidth / level->tileWidth + firstColumn + 1, level->columnCount);
    for (int32_t row = 0; row < level->rowCount; ++row)
    {
        for (int32_t column = firstColumn; column < endColumn; ++column)
        {
            const int32_t tile = static_cast<int8_t>(level->tiles[level->columnCount * row + column]);
            if (tile <= 0 || tile >= kTileSprites)
                continue;
            const Matrix44 place = Translation(static_cast<float>(column * level->tileWidth),
                                               static_cast<float>(row * level->tileHeight), 0.0f);
            KlungosDLCRenderer_DrawSpriteWithMatrix(renderer, dlc->tileSprites[tile], Multiply(place, view));
        }
    }
    for (KlungosDLCPickup* const pickup : level->pickups)
        KlungosDLCRenderer_DrawSpriteWithMatrix(dlc->renderer, pickup, view);
    const float limit = static_cast<float>(dlc->screenWidth) + dlc->scrollX + 100.0f;
    const float share = dlc->ticks.Share();
    for (KlungosDLCBlob* const blob : level->blobs)
    {
        if (blob->x > limit)
            continue;
        const KlungoShownSprite shown(blob, share);
        if (blob->fallDirection)
            SetPosition(blob, blob->x - 1.0f, blob->y - 1.0f);
        Class82121B88_shared_823C22E8(dlc->renderer, blob, view);
    }
    for (KlungosDLCBurst* const burst : level->bursts)
    {
        const Matrix44 place = Multiply(*KlungosDLCSprite_GetTransform(burst), view);
        for (KlungosDLCSprite* const piece : burst->children)
        {
            const KlungoShownSprite shown(piece, share);
            KlungosDLCRenderer_DrawSpriteWithMatrix(dlc->renderer, piece, place);
        }
    }
}

// 0x823CA1F0. Each solid tile the moved box overlaps pushes it out by the shortest open way, up, left or
// down, if that's within half a tile.
void KlungosDLCShip_vf1_helper_823CA1F0(const KlungosDLCLevel* level, D3DXVector2 position, D3DXVector2 half,
                                       D3DXVector2 velocity, D3DXVector2* moved, bool* floor, bool* ceiling)
{
    *moved = velocity;
    float x = position.x + velocity.x;
    float y = position.y + velocity.y;
    float left = x - half.x;
    float right = x + half.x;
    float top = y - half.y;
    float bottom = y + half.y;
    const float scanLeft = std::min(position.x - half.x - 2.0f, left - 2.0f);
    const float scanTop = std::min(top + 2.0f, position.y - half.y - 10.0f);
    const float scanRight = std::min(position.x + half.x, right);
    const float scanBottom = std::min(position.y + half.y, bottom);
    const float tileWidth = static_cast<float>(level->tileWidth);
    const float tileHeight = static_cast<float>(level->tileHeight);
    const int32_t firstRow = static_cast<int32_t>(scanTop / tileHeight);
    const int32_t firstColumn = static_cast<int32_t>(scanLeft / tileWidth);
    const int32_t lastRow = static_cast<int32_t>((tileWidth + scanBottom) / tileHeight);
    const int32_t lastColumn = static_cast<int32_t>((tileWidth + scanRight) / tileWidth);
    for (int32_t row = firstRow; row <= lastRow; ++row)
    {
        for (int32_t column = firstColumn; column <= lastColumn; ++column)
        {
            if (!IsSolid(TileAt(level, column, row)))
                continue;
            const float tileTop = static_cast<float>(level->tileHeight * row);
            const float tileBottom = static_cast<float>((row + 1) * level->tileHeight);
            const float tileLeft = static_cast<float>(level->tileWidth * column);
            const float tileRight = static_cast<float>((column + 1) * level->tileWidth);
            if (!(top <= tileBottom && bottom >= tileTop && right >= tileLeft && left <= tileRight))
                continue;
            D3DXVector2 pushes[3];
            int32_t count = 0;
            if (!IsSolid(TileAt(level, column, row - 1)))
                pushes[count++] = {0.0f, tileTop - bottom};
            if (!IsSolid(TileAt(level, column - 1, row)))
                pushes[count++] = {tileLeft - right, 0.0f};
            if (!IsSolid(TileAt(level, column, row + 1)))
                pushes[count++] = {0.0f, tileBottom - top};
            if (!count)
                continue;
            D3DXVector2 push = pushes[0];
            for (int32_t i = 1; i < count; ++i)
            {
                if (pushes[i].x * pushes[i].x + pushes[i].y * pushes[i].y < push.y * push.y + push.x * push.x)
                    push = pushes[i];
            }
            if (std::sqrt(push.x * push.x + push.y * push.y) > tileWidth * 0.5f)
                continue;
            x += push.x;
            y += push.y;
            moved->x = x - position.x;
            moved->y = y - position.y;
            left = x - half.x;
            top = y - half.y;
            right = half.x + x;
            bottom = half.y + y;
        }
    }
    *floor = y < position.y + velocity.y && velocity.y > 0.0f;
    *ceiling = y > position.y + velocity.y;
}

// 0x823CA7C8
int32_t KlungosDLCLevel_GetTileAtPos(const KlungosDLCLevel* level, D3DXVector2 position)
{
    const int32_t column = static_cast<int32_t>(position.x / static_cast<float>(level->tileWidth));
    const int32_t row = static_cast<int32_t>(position.y / static_cast<float>(level->tileHeight));
    return TileAt(level, column, row);
}

// 0x823CA868. The blobs: left behind ones go; the rest animate, move, take the shots and can hit the ship.
void Class82121B88_vf0_helper_823CA868(KlungosDLCLevel* level, float frameTime)
{
    KlungosDLC* const dlc = level->dlcGame;
    const KlungosDLCShip* const player = dlc->ship;
    const int32_t shipLeft = static_cast<int32_t>(player->x - player->halfWidth);
    const int32_t shipRight = static_cast<int32_t>(player->x + player->halfWidth) - 5;
    const int32_t shipTop = static_cast<int32_t>(player->y - player->halfHeight) + 2;
    const int32_t shipBottom = static_cast<int32_t>(player->y + player->halfHeight) - 2;
    std::vector<KlungosDLCBlob*>& blobs = level->blobs;
    for (auto it = blobs.begin(); it != blobs.end();)
    {
        KlungosDLCBlob* const blob = *it;
        if (blob->x + 20.0f < dlc->scrollX)
        {
            delete blob;
            it = blobs.erase(it);
            continue;
        }
        if (++blob->stepTicks >= blob->ticksPerStep)
        {
            blob->stepTicks -= blob->ticksPerStep;
            blob->sequenceStep = (blob->sequenceStep + 1) % blob->sequenceLength;
        }
        blob->hitFramesLeft = std::max(blob->hitFramesLeft - 1, 0);
        const int32_t frame = blob->frameSequence[blob->sequenceStep];
        KlungosDLCSprite_SetTexture(blob, blob->texture, blob->hitFramesLeft > 0 ? blob->hitRects[frame] : blob->frameRects[frame]);
        if (blob->x > static_cast<float>(dlc->screenWidth) + dlc->scrollX + 100.0f)
        {
            ++it;
            continue;
        }
        blob->Update(frameTime);
        bool burst = false;
        std::vector<KlungosDLCShot*>& shots = dlc->shots;
        for (auto shotIt = shots.begin(); shotIt != shots.end();)
        {
            KlungosDLCShot* const shot = *shotIt;
            if (shot->x >= static_cast<float>(dlc->screenWidth) + dlc->scrollX)
            {
                ++shotIt;
                continue;
            }
            const float right = shot->x + 7.0f;
            const float left = right - shot->speed - 6.0f;
            const float reach = static_cast<float>(blob->textureRect.y2 - blob->textureRect.y1) * blob->scaleX * 0.36f;
            float closest = 0.0f;
            if (left <= blob->x && right >= blob->x)
                closest = ((blob->x - left) / (right - left)) * (right - left) + left;
            const float dx = blob->x - closest;
            const float dy = blob->y - shot->y;
            if (std::sqrt(dx * dx + dy * dy) > reach)
            {
                ++shotIt;
                continue;
            }
            if (blob->isShotproof)
            {
                blob->hitFramesLeft = 3;
                PlayCue(dlc, &dlc->blobHitCue, 0.5f);
            }
            else
            {
                PlayCue(dlc, &dlc->blobBurstCue, 0.35f);
                level->bursts.push_back(new KlungosDLCBurst(dlc, D3DXVector2{blob->x, blob->y}, dlc->spriteRects[kRectBurst]));
                delete blob;
                it = blobs.erase(it);
                burst = true;
            }
            delete shot;
            shotIt = shots.erase(shotIt);
            if (burst)
                break;
        }
        if (burst)
            continue;
        const int32_t blobLeft = static_cast<int32_t>(blob->x - blob->halfWidth);
        const int32_t blobRight = static_cast<int32_t>(blob->x + blob->halfWidth);
        const int32_t blobTop = static_cast<int32_t>(blob->y - blob->halfHeight);
        const int32_t blobBottom = static_cast<int32_t>(blob->y + blob->halfHeight);
        if (!(shipLeft >= blobRight || shipRight <= blobLeft || shipTop >= blobBottom || shipBottom <= blobTop) &&
            dlc->ship->state != kShipDying)
        {
            KlungosDLCShip_SetState(dlc->ship, kShipDying);
        }
        ++it;
    }
}

// 0x823CAF00. The bursts run until their frames are up.
void Class82121B88_vf0_helper_823CAF00(KlungosDLCLevel* level, float frameTime)
{
    std::vector<KlungosDLCBurst*>& bursts = level->bursts;
    for (auto it = bursts.begin(); it != bursts.end();)
    {
        KlungosDLCBurst* const burst = *it;
        burst->Update(frameTime);
        if (burst->framesLeft)
        {
            ++it;
            continue;
        }
        delete burst;
        it = bursts.erase(it);
    }
}

// 0x823CB038. Pickups the ship's box holds take effect; 4 and 5 need only half the box, on its gravity's side.
void Class82121B88_vf0_helper_823CB038(KlungosDLCLevel* level)
{
    KlungosDLC* const dlc = level->dlcGame;
    KlungosDLCShip* const player = dlc->ship;
    std::vector<KlungosDLCPickup*>& pickups = level->pickups;
    for (auto it = pickups.begin(); it != pickups.end();)
    {
        KlungosDLCPickup* const pickup = *it;
        const float left = player->x - player->halfWidth;
        const float right = player->x + player->halfWidth;
        float top = player->y - player->halfHeight;
        float bottom = player->y + player->halfHeight;
        const int32_t kind = pickup->pickupKind;
        if (kind == 4 || kind == 5)
        {
            if (player->gravityDirection == 1)
                top += player->halfHeight;
            else
                bottom -= player->halfHeight;
        }
        if (!(pickup->x > left && pickup->x < right && pickup->y > top && pickup->y < bottom))
        {
            ++it;
            continue;
        }
        switch (kind)
        {
        case 4:
        case 5:
            KlungosDLC_PlaySoundCue(dlc, &dlc->pickupCue);
            player->firstFrame = 100;
            player->flySpeed = 6.0f;
            player->mode = 1;
            KlungosDLCShip_SetFrame(player, player->animationFrame + 100);
            break;
        case 1:
            KlungosDLC_PlaySoundCue(dlc, &dlc->startCue);
            player->mode = 2;
            player->flySpeed = 8.0f;
            player->firstFrame = 102;
            KlungosDLCShip_SetFrame(player, player->animationFrame + 102);
            break;
        case 0:
            KlungosDLC_PlaySoundCue(dlc, &dlc->normalModeCue);
            player->firstFrame = 98;
            player->flySpeed = 4.0f;
            player->mode = 0;
            KlungosDLCShip_SetFrame(player, player->animationFrame + 98);
            break;
        case 3:
            KlungosDLC_PlaySoundCue(dlc, &dlc->pickupCue);
            player->gravityDirection = -1;
            SetScale(player, 1.0f, -1.0f);
            break;
        case 2:
            KlungosDLC_PlaySoundCue(dlc, &dlc->pickupCue);
            player->gravityDirection = 1;
            SetScale(player, 1.0f, 1.0f);
            break;
        case 6:
            Player_AwardAchievement(g_session.players[0], kAchievementAward);
            Player_SetFlag(g_session.players[0], 0, kFlagAwardFound, true);
            break;
        default:
            break;
        }
        delete pickup;
        it = pickups.erase(it);
    }
}

// 0x823CB390
KlungosDLCLevel::~KlungosDLCLevel()
{
    DeleteAll(decorations);
    DeleteAll(blobs);
    DeleteAll(bursts);
    DeleteAll(pickups);
    delete[] tiles;
    tiles = nullptr;
}

// 0x823CBCC8
KlungosDLCPickup::KlungosDLCPickup(D3DTexture* texture, D3DRect rect, D3DXVector2 position, int32_t kind)
    : KlungosDLCSprite(texture, rect, nullptr)
{
    x = position.x;
    y = position.y;
    pickupKind = kind;
    transformChanged = 1;
    averageSize = static_cast<float>((rect.x2 - rect.x1) + (rect.y2 - rect.y1)) * 0.5f;
}

// 0x823CBD80 is KlungosDLCPickup's deleting dtor: KlungosDLCSprite's body, then Mem_Free.
