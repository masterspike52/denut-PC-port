#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"

struct DialogSceneView;
struct ModelInstance;

constexpr int kBingoRows = 12;
constexpr int kBingoColours = 7; // six jinjo colours, then "free"

// The "showdowntownsettings_jinjobingo" asset; offsets are the Xbox's.
struct JinjoBingoSettings
{
    char rowPrizeFlagNames[kBingoRows][64]; // 0x00, each row's prize: the flag of the block set it unlocks
    int32_t columnNotes[kBingoRows];        // 0x300, each column's notes
    uint8_t unk330[8];
    AssetId leaveDialog;       // 0x338, the dialog for leaving
    AssetId rowPrizeDialog;    // 0x33C, for a row's prize
    AssetId columnPrizeDialog; // 0x340, for a column's notes
    AssetId greetingDialog;    // 0x344, the greeting until flag 0x6BC is set
    AssetId firstPickUpDialog; // 0x348, for the first token picked up, until flag 0x6BD is set
    AssetId firstPlacedDialog; // 0x34C, for the first token placed, until flag 0x6BE is set
};

// A jinjo colour's pile of tokens, 20 bytes on the Xbox.
struct JinjoBingoToken
{
    void* button = nullptr;       // 0x00, "jinjo<colour>", the button that picks one up
    void* countText = nullptr;    // 0x04, "jinjo<colour>Count"
    void* textureAsset = nullptr; // 0x08, the "jinjotoken<colour>" asset
    void* texture = nullptr;      // 0x0C, its XUI texture
    int32_t count = 0;            // 0x10, the tokens left, the first player's counter 67 on
};

// A colour's square backgrounds, 16 bytes on the Xbox.
struct JinjoBingoBackground
{
    void* textureAsset = nullptr;       // 0x00, the "jinjobingo_background<colour>" asset
    void* activeTextureAsset = nullptr; // 0x04, the "jinjobingo_activebackground<colour>" asset
    void* texture = nullptr;            // 0x08, textureAsset's XUI texture
    void* activeTexture = nullptr;      // 0x0C, activeTextureAsset's
};

// A row's prize, 72 bytes on the Xbox.
struct JinjoBingoPrize
{
    ModelInstance* model = nullptr; // 0x00, the first block of the block set, or null
    char16_t name[32] = {};         // 0x04, its name
    float modelRadius = 0.0f;       // 0x44, its model's radius
};

// The JinjoBingo_c scene (scene 37, vtable 0x8215FE18), 2048 bytes on the Xbox: a triangle of squares, row i
// holding i + 1, that take the jinjo tokens of their colour. Offsets in comments are the Xbox's.
struct JinjoBingo : UIScene
{
    JinjoBingo();                                                   // inline in JinjoBingo_c_CreateInstance
    ~JinjoBingo() override;                                         // 0x825D12F0, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825D1218
    int32_t OnInit(const void* data) override;                      // 0x825D1348
    void vf5() override;                                            // 0x825D1AD0
    void vf6(float frameTime) override;                             // 0x825D21F8
    int32_t vf13(void* source, int32_t unk, uint8_t user) override; // 0x825D1C38

    uint8_t unkB1[0xC0 - 0xB1];
    void* backButton = nullptr;      // 0xC0, "backButton"
    int32_t isLeaving = 0;           // 0xC4, set once back left; vf6 hides the full viewport once the dialogs are done
    uint8_t colouredSquareCount = 0; // 0xC8, the coloured squares, numbered by OnInit
    uint8_t unkC9[3];
    void* squares[kBingoRows][kBingoRows] = {}; // 0xCC, "box1" to "box78" in row order
    void* columnPrizeNameText = nullptr; // 0x30C, "columnPrizeNameText": the focused row's prize
    void* rowPrizeValue = nullptr;       // 0x310, "rowPrizeValue": the focused column's notes
    void* rowPrizeText = nullptr;        // 0x314, "rowPrizeText"
    void* columnPrizeText = nullptr;     // 0x318, "columnPrizeText"
    void* titleText = nullptr;           // 0x31C, "titleText"
    void* acceptText = nullptr;          // 0x320, "XuiText1": picking up or placing a token
    void* cancelText = nullptr;          // 0x324, "XuiText2": dropping it, or back
    uint32_t prizeCue = 0;               // 0x328, the cue a line's prize plays
    JinjoBingoToken tokens[kBingoColours]; // 0x32C, the last is unused
    JinjoBingoBackground backgrounds[kBingoColours]; // 0x3B8
    int32_t areSquaresSetUp = 0;       // 0x428, set once vf6 has set the squares up
    int32_t heldTokenSource = 0;       // 0x42C, the token held: 0 none, 1 from its pile, 2 from a square
    int32_t heldTokenColour = 0;       // 0x430, its colour
    void* heldTokenSquare = nullptr;   // 0x434, the square it came from
    void* crossTextureAsset = nullptr; // 0x438, the "jinjobingo_cross" asset
    void* crossTexture = nullptr;      // 0x43C, its XUI texture
    char16_t crossTexturePath[32] = {}; // 0x440, its path
    void* blockPreview = nullptr; // 0x480, "blockPreview"
    DialogSceneView* prizeView = nullptr; // 0x484, the view of the prize model in blockPreview, Mem_Alloc'd
    float prizeAngles[3] = {};   // 0x488, the prize model's turn; the yaw spins
    JinjoBingoPrize prizes[kBingoRows]; // 0x494
    const JinjoBingoSettings* settings = nullptr; // 0x7F4
    uint8_t unk7F8[8];
};

// The "BingoSquare" control on "XuiCheckbox" (vtable 0x8215FF4C), 48 bytes on the Xbox: checked, it holds a token.
struct BingoSquare
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    virtual int32_t ObjectProc(XuiMessage* message);    // UIScene's 0x823AF840, HandleMessage
    virtual int32_t HandleMessage(XuiMessage* message); // 0x825D3090
    virtual ~BingoSquare();                             // 0x825D30C8, its deleting form

    void* object = nullptr;                // 0x04, its XUI handle
    int32_t state = 0;                     // 0x08, 0 empty, 1 holding a token, 2 free or in a finished line
    void* tokenPlacedImage = nullptr;      // 0x0C, "tokenPlacedImage"
    void* tokenOverImage = nullptr;        // 0x10, "tokenOverImage"
    void* squareNumberText = nullptr;      // 0x14, "squareNumberText"
    void* tokenOverlayImage = nullptr;     // 0x18, "tokenOverlayImage"
    void* backgroundImage = nullptr;       // 0x1C, "backgroundImage"
    void* activeBackgroundImage = nullptr; // 0x20, "activebackgroundImage"
    int32_t colour = 0;                    // 0x24, its colour, 6 for free
    uint8_t number = 0;                    // 0x28, its number, 0 for free
    uint8_t unk29[3];
    int32_t isVisualSetUp = 0;     // 0x2C, set once BingoSquare_SetupVisual found its children
};

// Notify 6's data from a square.
struct BingoSquareNotify
{
    int32_t number; // 0x00, the square's number
    int32_t state;  // 0x04, its new state
};

extern void* g_bingoSquareClass;     // the BingoSquare class, looked up on first use
extern void* g_bingoCheckboxClass;   // the XuiCheckbox class, looked up with it
extern void* g_jinjoBingoClass;      // the JinjoBingo_c class
extern void* g_jinjoBingoSceneClass; // the XuiScene class, with it

BingoSquare* BingoSquare_FromHandle(void* object);                          // 0x825D1058
int32_t BingoSquare_CreateInstance(void* object, void** instance);         // 0x825D10D0
int32_t JinjoBingo_c_CreateInstance(void* object, void** instance);        // 0x825D1188
int32_t JinjoBingo_c_HandleNavigate(JinjoBingo* scene, XuiNavigateData* data, int32_t* handled); // 0x825D1E38
// Shows the focused square's row prize and column notes.
int32_t UsesStr_jinjobingo_mysteryprize(JinjoBingo* scene, void* control); // 0x825D2020
// Places the held token on the square.
void JinjoBingo_c_vf1_helper_825D2410(JinjoBingo* scene, void* square);    // 0x825D2410
// Picks up a token of colour heldTokenColour: only the empty squares of that colour can take it.
void UsesStr_tex_jinjotoken_s(JinjoBingo* scene);                          // 0x825D2500
void JinjoBingo_c_CheckCompletedLines(JinjoBingo* scene, uint8_t row, uint8_t column); // 0x825D26E8
bool JinjoBingo_c_FindSquare(const JinjoBingo* scene, void* control, uint8_t* row, uint8_t* column); // 0x825D2A10
// Drops whatever's held and shows the squares and piles as they are.
void JinjoBingo_shared_825D2AB0(JinjoBingo* scene);                        // 0x825D2AB0
// The pile's count text, or every pile's for 7.
void JinjoBingo_c_UpdateTokenCountText(JinjoBingo* scene, int32_t colour); // 0x825D2BC0
int32_t JinjoBingo_c_UpdateButtonPrompts(JinjoBingo* scene, void* control); // 0x825D2C70
void JinjoBingo_c_RegisterClasses();                                       // 0x825D2DF8
void BingoSquare_vf1_helper_825D2FC8(XuiMessage* message, XuiNotifyData* notify, BingoSquareNotify* data,
                                     void* source, uint8_t number, int32_t state); // 0x825D2FC8
int32_t BingoSquare_SetPlacedState(BingoSquare* square, int32_t state, int32_t* handled); // 0x825D3110
void BingoSquare_SetupVisual(BingoSquare* square);                         // 0x825D3250
// Shows the square with the free backgrounds and no number or token.
void UsesStr_tex_jinjobingo_background_s(BingoSquare* square);             // 0x825D33A8
