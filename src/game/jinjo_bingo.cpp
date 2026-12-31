#include "game/jinjo_bingo.h"

#include "core/block_pool.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/asset_handlers.h"
#include "game/audio.h"
#include "game/game_state.h"
#include "game/garage_block_sets.h"
#include "game/hud_indicators.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/mp_level_game.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/trophy_thomas.h"
#include "game/ui.h"
#include "game/world_info.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kJinjoBingoScene = 37;
constexpr uint32_t kMessageNotify = 14;
constexpr uint32_t kMessageNavigate = 2022;
constexpr uint32_t kMessageSetCheck = 2001;
constexpr int32_t kNotifyFocus = 2;
constexpr int32_t kNotifySquare = 6;
constexpr int32_t kJinjos = 6;
constexpr int32_t kFree = 6;
constexpr int32_t kAllColours = 7; // UpdateTokenCountText's every pile
constexpr int32_t kTokenCounters = 67; // the first colour's index in the first player's counters, offset 0x10C
constexpr int32_t kPathSize = 2048;
constexpr int32_t kNameSize = 32;
constexpr int32_t kPrizeRowsShown = 7; // the rows below show their prize before they're finished
constexpr int32_t kMarkedColumns = 8;  // columns below it are marked when finished
constexpr int32_t kMarkedRowsFrom = 3; // rows above it likewise
constexpr int32_t kModelBoundsSlot = 5; // chunk 5: its radius at 0x10
constexpr float kPrizePitch = 0.34906584f; // flt_82109ABC, 20 degrees
constexpr float kPrizeSpin = 2.0f;
constexpr uint32_t kTextEnabled = 0xFFFFFFFFu;
constexpr uint32_t kTextDisabled = 0x808080FFu;
constexpr uint32_t kLineAchievement = 0x17;

// The flags the dialogs wait on.
constexpr uint32_t kGreetedFlag = 0x6BC;
constexpr uint32_t kPickedUpFlag = 0x6BD;
constexpr uint32_t kPlacedFlag = 0x6BE;

// The square states.
constexpr int32_t kEmpty = 0;
constexpr int32_t kHolding = 1;
constexpr int32_t kDone = 2;

// The held token.
constexpr int32_t kHeldNone = 0;
constexpr int32_t kHeldFromPile = 1;
constexpr int32_t kHeldFromSquare = 2;

// The navigation directions.
constexpr uint32_t kLeft = 0;
constexpr uint32_t kRight = 1;
constexpr uint32_t kUp = 2;
constexpr uint32_t kDown = 3;

// The cues.
constexpr int32_t kMoveCue = 2;
constexpr int32_t kDisabledCue = 9;
constexpr int32_t kPlaceCue = 10;
constexpr int32_t kTokenCue = 11;

constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0

// The colours by index, at 0x82D8B0C0 for the squares and 0x82D8B280 for the scene; both say the same.
const char16_t kSquareColourNames[kBingoColours][32] = {u"blue", u"green", u"orange", u"pink", u"red", u"yellow", u"free"};
const char16_t kTokenColourNames[kBingoColours][32] = {u"blue", u"green", u"orange", u"pink", u"red", u"yellow", u"free"};

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

bool FlagSet(uint32_t flag)
{
    return (g_session.players[0]->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

GameWorld* World(const JinjoBingo* scene)
{
    return scene->app->activeWorld;
}

// The 1-based index of the named flag, or 0.
uint32_t FlagIndex(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                         g_gameStateDefinition.flagNames + 1, name);
    return index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
}

BingoSquare* Square(const JinjoBingo* scene, int32_t row, int32_t column)
{
    return BingoSquare_FromHandle(scene->squares[row][column]);
}

// Whether every square of the column, or of the row, holds a token or is done.
bool ColumnDone(const JinjoBingo* scene, int32_t column)
{
    for (int32_t row = 0; row < kBingoRows; ++row)
    {
        void* const square = scene->squares[row][column];
        if (XuiHandleIsValid(square) && BingoSquare_FromHandle(square)->state == kEmpty)
            return false;
    }
    return true;
}

bool RowDone(const JinjoBingo* scene, int32_t row)
{
    for (int32_t column = 0; column < kBingoRows; ++column)
    {
        void* const square = scene->squares[row][column];
        if (XuiHandleIsValid(square) && BingoSquare_FromHandle(square)->state == kEmpty)
            return false;
    }
    return true;
}

void MarkDone(void* square)
{
    if (!XuiHandleIsValid(square))
        return;
    BingoSquare* const found = BingoSquare_FromHandle(square);
    found->state = kDone;
    BingoSquare_ShowAsFree(found);
}

void PlayPrizeCue(JinjoBingo* scene)
{
    if (!scene->prizeCue)
        return;
    const GameWorld* const world = World(scene);
    Audio_PlayCueHash(&scene->prizeCue, world->audioWorkspace, 1.0f);
    LevelScript_RecordCue(nullptr, &scene->prizeCue, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
}

// Each finished line notes progress flag 6 of set 4.
void NoteLineDone()
{
    Player_SetProgressFlag(g_session.players[0], 4, 6, false);
    g_hasNewProgress = 1;
}

// Puts back the token held: one from a square is checked again, one from a pile goes back on it.
void DropHeld(JinjoBingo* scene)
{
    Audio_PlayCueFromTable(g_frontendSounds, kTokenCue);
    if (scene->heldTokenSource == kHeldFromSquare)
    {
        XuiControl_Check(scene->heldTokenSquare);
    }
    else if (scene->heldTokenSource == kHeldFromPile)
    {
        ++scene->tokens[scene->heldTokenColour].count;
        JinjoBingo_ClearHeldToken(scene);
    }
}

void ClearPreview(JinjoBingo* scene)
{
    DialogSceneView* const view = scene->prizeView;
    view->model = nullptr;
    XuiClassDynamicTexture_Clear(view->target);
}

void GoTo(XuiNavigateData* data, void* target)
{
    if (XuiHandleIsValid(target))
        data->target = target;
}

// Loads the named texture asset and makes its XUI texture from the path; the asset stays null without one.
void LoadTexture(const char16_t* nameFormat, const char16_t* pathFormat, const char16_t* colour, void** asset,
                 void** texture, bool checkAsset)
{
    char16_t text[kPathSize] = {};
    char ascii[kPathSize] = {};
    WString_Printf(text, kPathSize, nameFormat, colour);
    WString_ToAscii(ascii, text, kPathSize);
    AssetId id = 0;
    if (!NamedAssets_Find(ascii, &id) || !id)
        return;
    *asset = Asset_Get(&id, 0);
    if (checkAsset && !*asset)
        return;
    char16_t path[kPathSize] = {};
    WString_Printf(path, kPathSize, pathFormat, colour);
    XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(*asset), path, texture, 0);
}

void ReleaseTexture(void*& asset, void* texture)
{
    if (!asset)
        return;
    XuiTextureCache_Release(texture, 1);
    Asset_Release(asset);
    asset = nullptr;
}

template <typename Object>
int32_t CreateObject(void* object, void** instance, Object* created)
{
    *instance = nullptr;
    if (!created)
        return kEOutOfMemory;
    created->object = object;
    *instance = created;
    return 0;
}
} // namespace

void* g_bingoSquareClass;     // 0x82E10808
void* g_bingoCheckboxClass;   // 0x82E10804
void* g_jinjoBingoClass;      // 0x82E10800
void* g_jinjoBingoSceneClass; // 0x82E107FC

// 0x825D1058
BingoSquare* BingoSquare_FromHandle(void* object)
{
    if (!g_bingoSquareClass)
    {
        g_bingoSquareClass = XuiFindClass(u"BingoSquare");
        g_bingoCheckboxClass = XuiFindClass(u"XuiCheckbox");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<BingoSquare*>(instance);
}

// 0x825D10D0
int32_t BingoSquare_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new BingoSquare());
}

// 0x825D1188
int32_t JinjoBingo_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new JinjoBingo());
}

JinjoBingo::JinjoBingo() : UIScene(kJinjoBingoScene)
{
    JinjoBingo_ClearHeldToken(this);
}

// 0x825D12F0 is JinjoBingo's deleting dtor: UIScene's dtor, then Mem_Free.
JinjoBingo::~JinjoBingo() = default;

// 0x825D1218. A focus shows the square's prizes; a square's notify places the held token or picks its own up.
int32_t JinjoBingo::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocus)
            return JinjoBingo_OnFocusMoved(this, notify->source);
        if (notify->kind == kNotifySquare)
        {
            void* const source = notify->source;
            const auto* const data = static_cast<const BingoSquareNotify*>(notify->payload);
            const BingoSquare* const square = BingoSquare_FromHandle(source);
            if (data->state)
            {
                JinjoBingo_OnTokenPlaced(this, source);
            }
            else
            {
                heldTokenSource = kHeldFromSquare;
                heldTokenColour = square->colour;
                heldTokenSquare = source;
                JinjoBingo_PickUpToken(this);
            }
            JinjoBingo_c_UpdateButtonPrompts(this, nullptr);
            return 0;
        }
    }
    if (message->id == kMessageNavigate)
        return JinjoBingo_c_HandleNavigate(this, static_cast<XuiNavigateData*>(message->payload), &message->isHandled);
    return UIScene::ProcessMessage(message);
}

// 0x825D1348. The Xbox loads the settings without checking they were found.
int32_t JinjoBingo::OnInit(const void*)
{
    Profile* const first = g_session.players[0];
    AssetId id = 0;
    NamedAssets_Find("showdowntownsettings_jinjobingo", &id);
    settings = static_cast<const JinjoBingoSettings*>(Asset_Get(&id, 1));

    char ascii[kPathSize] = {};
    WString_ToAscii(ascii, u"jinjobingo_cross", kNameSize);
    if (NamedAssets_Find(ascii, &id) && id)
    {
        crossTextureAsset = Asset_Get(&id, 0);
        if (crossTextureAsset)
        {
            WString_Printf(crossTexturePath, kNameSize, u"tex://%s", u"jinjobingo_cross");
            XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(crossTextureAsset), crossTexturePath, &crossTexture, 0);
        }
    }

    char16_t text[kPathSize] = {};
    for (int32_t colour = 0; colour < kBingoColours; ++colour)
    {
        const char16_t* const name = kTokenColourNames[colour];
        if (colour < kJinjos)
        {
            JinjoBingoToken& token = tokens[colour];
            WString_Printf(text, kPathSize, u"jinjo%s", name);
            XuiElementGetChildById(object, text, &token.button);
            WString_Printf(text, kPathSize, u"jinjo%sCount", name);
            XuiElementGetChildById(object, text, &token.countText);
            token.count = first->counters[kTokenCounters + colour];
            LoadTexture(u"jinjotoken%s", u"tex://jinjotoken%s", name, &token.textureAsset, &token.texture, true);
        }
        JinjoBingoBackground& background = backgrounds[colour];
        LoadTexture(u"jinjobingo_background%s", u"tex://jinjobingo_background%s", name, &background.textureAsset,
                    &background.texture, false);
        LoadTexture(u"jinjobingo_activebackground%s", u"tex://jinjobingo_activebackground%s", name,
                    &background.activeTextureAsset, &background.activeTexture, false);
    }

    uint8_t number = 0;
    for (int32_t row = 0; row < kBingoRows; ++row)
    {
        for (int32_t column = 0; column <= row; ++column)
        {
            WString_Printf(text, kPathSize, u"box%i", ++number);
            void*& handle = squares[row][column];
            XuiElementGetChildById(object, text, &handle);
            const char16_t* const label = XuiControl_GetOuterText(handle);
            int32_t colour = 0;
            while (WString_Compare(label, kTokenColourNames[colour]))
            {
                if (++colour > kFree)
                {
                    colour = kFree;
                    break;
                }
            }
            BingoSquare* const square = BingoSquare_FromHandle(handle);
            const uint8_t squareNumber = colour < kFree ? ++colouredSquareCount : static_cast<uint8_t>(0);
            square->colour = colour;
            square->number = squareNumber;
            square->state = colour == kFree ? kDone : Player_IsProgressFlagSet(first, 3, squareNumber - 1);
            XuiSend_XM_CONTROL_SET_ENABLE(square->object, 0);
            XuiControl_SetChecked(square->object, square->state);
        }
    }

    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"blockPreview", &blockPreview);
    XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(blockPreview);
    for (int32_t row = 0; row < kBingoRows; ++row)
    {
        JinjoBingoPrize& prize = prizes[row];
        AssetId block = 0;
        Unlockables_GetFirstBlockOfSet(FlagIndex(settings->rowPrizeFlagNames[row]), &block, nullptr);
        if (!block)
        {
            prize.model = nullptr;
            continue;
        }
        auto* const asset = static_cast<GarageBlockAsset*>(Asset_Get(&block, 1));
        prize.model = ModelInstance_Create(&asset->modelAsset, 1, nullptr, nullptr);
        const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(prize.model->asset->parts));
        prize.modelRadius = static_cast<const float*>(chunks->chunks[kModelBoundsSlot])[4];
        LocTextReader_Get(&g_blockText, asset->textKey, prize.name, kNameSize, 1);
        Asset_Release(asset);
    }
    prizeAngles[1] = 0.0f;
    prizeAngles[2] = 0.0f;
    prizeAngles[0] = kPrizePitch;
    prizeView = DialogSceneView_Create(texture, nullptr, nullptr, 0.0f, nullptr, nullptr);

    XuiElementGetChildById(object, u"columnPrizeNameText", &columnPrizeNameText);
    XuiElementGetChildById(object, u"rowPrizeValue", &rowPrizeValue);
    XuiElementGetChildById(object, u"columnPrizeText", &columnPrizeText);
    GameText_GetIngame("jinjobingo_columnprize", text, kPathSize, 1);
    XuiTextElement_SetText(columnPrizeText, text);
    XuiElementGetChildById(object, u"rowPrizeText", &rowPrizeText);
    GameText_GetIngame("jinjobingo_rowprize", text, kPathSize, 1);
    XuiTextElement_SetText(rowPrizeText, text);
    XuiElementGetChildById(object, u"titleText", &titleText);
    GameText_GetIngame("jinjobingo_title", text, kPathSize, 1);
    XuiTextElement_SetText(titleText, text);
    XuiElementGetChildById(object, u"XuiText1", &acceptText);
    XuiTextElement_SetText(acceptText, u"");
    XuiElementGetChildById(object, u"XuiText2", &cancelText);
    XuiTextElement_SetText(cancelText, u"");

    JinjoBingo_c_UpdateTokenCountText(this, kAllColours);
    usesSceneStacks = 1;
    XuiElement_FocusForUser(object, userIndex);
    isLeaving = 0;
    if (!FlagSet(kGreetedFlag))
        UIScene_QueueDialog(this, &settings->greetingDialog);
    const GameWorld* const world = World(this);
    prizeCue = world->objectHolder ? world->objectHolder->prizeCue : 0;
    return 1;
}

// 0x825D1AD0. Only the jinjos' token assets are released; the seventh entry's background is released on its own.
void JinjoBingo::OnDestroy()
{
    for (int32_t colour = 0; colour < kJinjos; ++colour)
    {
        ReleaseTexture(tokens[colour].textureAsset, tokens[colour].texture);
        ReleaseTexture(backgrounds[colour].textureAsset, backgrounds[colour].texture);
        ReleaseTexture(backgrounds[colour].activeTextureAsset, backgrounds[colour].activeTexture);
    }
    ReleaseTexture(backgrounds[kFree].textureAsset, backgrounds[kFree].texture);
    ReleaseTexture(backgrounds[kFree].activeTextureAsset, backgrounds[kFree].activeTexture);
    ReleaseTexture(crossTextureAsset, crossTexture);
    for (JinjoBingoPrize& prize : prizes)
    {
        if (prize.model)
        {
            DelayedRelease_Schedule(prize.model);
            prize.model = nullptr;
        }
    }
    if (prizeView)
    {
        ClearPreview(this);
        Mem_Free(prizeView);
        prizeView = nullptr;
    }
    Asset_Release(const_cast<JinjoBingoSettings*>(settings));
    settings = nullptr;
}

// 0x825D1C38. Back drops the held token, or else hides the scene and plays the leaving dialog; a pile with
// tokens left hands one over.
int32_t JinjoBingo::OnPressing(void* source, int32_t, uint8_t)
{
    if (source == backButton)
    {
        if (IngameView_GetComponentInfoScene(g_app->layoutStack, ScenePlayer(this)))
            return 0;
        if (heldTokenSource)
        {
            DropHeld(this);
            return 0;
        }
        if (isLeaving != 1)
        {
            const AssetId* const dialog = &settings->leaveDialog;
            XuiElementSetShow(object, 0);
            usesSceneStacks = 0;
            UIScene_UnregisterFocus(this);
            if (dialog && *dialog)
                UIScene_QueueDialog(this, dialog);
        }
        isLeaving = 1;
        return 0;
    }
    uint32_t colour = 0;
    while (tokens[colour].button != source)
    {
        if (++colour >= kJinjos)
            break;
    }
    if (colour >= kJinjos || !tokens[colour].count)
    {
        if (!XuiControlIsEnabled(source))
            Audio_PlayCueFromTable(g_frontendSounds, kDisabledCue);
        return 0;
    }
    if (heldTokenSource)
        DropHeld(this);
    heldTokenColour = static_cast<int32_t>(colour);
    heldTokenSource = kHeldFromPile;
    JinjoBingo_PickUpToken(this);
    return 1;
}

// 0x825D1E38. Squares move across the triangle, the bottom row down to the piles under it; the piles move along
// and up to the bottom row. The Xbox lets the last pile move right to the unused seventh entry.
int32_t JinjoBingo_c_HandleNavigate(JinjoBingo* scene, XuiNavigateData* data, int32_t* handled)
{
    uint8_t row = 0;
    uint8_t column = 0;
    if (JinjoBingo_c_FindSquare(scene, data->source, &row, &column))
    {
        switch (data->direction)
        {
        case kLeft:
            if (column - 1 >= 0)
                GoTo(data, scene->squares[row][column - 1]);
            break;
        case kRight:
            if (column + 1 < kBingoRows)
                GoTo(data, scene->squares[row][column + 1]);
            break;
        case kUp:
            if (row - 1 >= 0)
                GoTo(data, scene->squares[row - 1][column]);
            break;
        case kDown:
        {
            void* const target = row + 1 >= kBingoRows ? scene->tokens[column >> 1].button
                                                       : scene->squares[row + 1][column];
            data->target = XuiHandleIsValid(target) ? target : nullptr;
            break;
        }
        default:
            break;
        }
        *handled = 1;
        return 0;
    }
    int32_t pile = 0;
    while (scene->tokens[pile].button != data->source)
    {
        if (++pile >= kJinjos)
            return 0;
    }
    if (data->direction == kLeft)
    {
        if (pile - 1 >= 0)
            GoTo(data, scene->tokens[pile - 1].button);
    }
    else if (data->direction == kRight)
    {
        if (pile + 1 < kBingoRows)
            GoTo(data, scene->tokens[pile + 1].button);
    }
    else if (data->direction < kDown)
    {
        GoTo(data, scene->squares[kBingoRows - 1][pile * 2]);
    }
    *handled = 1;
    return 0;
}

// 0x825D2020. Rows past the seventh hide their prize as a silhouette until they're finished.
int32_t JinjoBingo_OnFocusMoved(JinjoBingo* scene, void* control)
{
    if (scene->hadSelectionChange)
        Audio_PlayCueFromTable(g_frontendSounds, kMoveCue);
    JinjoBingo_c_UpdateButtonPrompts(scene, control);
    uint8_t row = 0;
    uint8_t column = 0;
    if (!JinjoBingo_c_FindSquare(scene, control, &row, &column))
    {
        ClearPreview(scene);
        XuiTextElement_SetText(scene->columnPrizeNameText, u"");
        return 0;
    }
    const JinjoBingoPrize& prize = scene->prizes[row];
    char16_t text[kNameSize];
    const char16_t* name = u"";
    if (prize.model)
    {
        const Vec4 centre{};
        DialogSceneView_SetModel(scene->prizeView, prize.model, kNoAngles, nullptr, &centre, prize.modelRadius);
        const bool shown = row <= kPrizeRowsShown || RowDone(scene, row);
        scene->prizeView->drawsSilhouette = !shown;
        if (shown)
        {
            name = prize.name;
        }
        else
        {
            GameText_GetIngame("jinjobingo_mysteryprize", text, kNameSize, 1);
            name = text;
        }
    }
    else
    {
        ClearPreview(scene);
    }
    XuiTextElement_SetText(scene->columnPrizeNameText, name);
    char16_t notes[kNameSize];
    GameText_GetIngame("jinjobingo_notes", notes, kNameSize, 1);
    WString_Printf(text, kNameSize, u"%i %s", scene->settings->columnNotes[column], notes);
    XuiTextElement_SetText(scene->rowPrizeValue, text);
    return 0;
}

// 0x825D21F8. The first frame sets the squares up and marks the lines already finished, without their prizes.
void JinjoBingo::Update(float frameTime)
{
    char16_t path[256] = {};
    DialogSceneView* const view = prizeView;
    prizeAngles[1] += frameTime * kPrizeSpin;
    view->angles[0] = prizeAngles[0];
    view->angles[1] = prizeAngles[1];
    view->angles[2] = prizeAngles[2];
    JinjoBingo_c_UpdateButtonPrompts(this, nullptr);
    if (!areSquaresSetUp)
    {
        for (int32_t row = 0; row < kBingoRows; ++row)
        {
            for (int32_t column = 0; column <= row; ++column)
            {
                BingoSquare* const square = Square(this, row, column);
                BingoSquare_SetupVisual(square);
                if (square->colour >= kJinjos || !tokens[square->colour].textureAsset)
                    continue;
                WString_Printf(path, 256, u"tex://jinjotoken%s", kTokenColourNames[square->colour]);
                if (square->isVisualSetUp)
                    XuiImageElement_SetImagePath(square->tokenPlacedImage, path);
                if (square->isVisualSetUp)
                    XuiImageElement_SetImagePath(square->tokenOverlayImage, u"");
            }
        }
        for (uint8_t row = 0; row < kBingoRows; ++row)
            JinjoBingo_c_CheckCompletedLines(this, row, 0);
        for (uint8_t column = 0; column < kBingoRows; ++column)
            JinjoBingo_c_CheckCompletedLines(this, kBingoRows - 1, column);
        areSquaresSetUp = 1;
        JinjoBingo_ClearHeldToken(this);
    }
    if (isLeaving == 1 && !RingQueue_Count(World(this)->level->dialogQueue))
        IngameView_HideFullViewport(g_app->layoutStack, ScenePlayer(this));
}

// 0x825D2410. The pile's count goes to the first player's counter, noting the time when it changed.
void JinjoBingo_OnTokenPlaced(JinjoBingo* scene, void* square)
{
    Profile* const first = g_session.players[0];
    if (!FlagSet(kPlacedFlag))
    {
        Player_SetFlag(first, 0, kPickedUpFlag, true);
        Player_SetFlag(first, 0, kPlacedFlag, true);
        UIScene_QueueDialog(scene, &scene->settings->firstPlacedDialog);
    }
    int32_t& counter = g_session.players[0]->counters[kTokenCounters + scene->heldTokenColour];
    const int32_t left = scene->tokens[scene->heldTokenColour].count;
    if (counter != left)
    {
        counter = left;
        Player_NoteProgressTime(g_session.players[0]);
    }
    uint8_t row = 0;
    uint8_t column = 0;
    if (JinjoBingo_c_FindSquare(scene, square, &row, &column))
        JinjoBingo_c_CheckCompletedLines(scene, row, column);
    Audio_PlayCueFromTable(g_frontendSounds, kPlaceCue);
    JinjoBingo_ClearHeldToken(scene);
}

// 0x825D2500. The other squares show the cross over them.
void JinjoBingo_PickUpToken(JinjoBingo* scene)
{
    if (!FlagSet(kPickedUpFlag))
    {
        Player_SetFlag(g_session.players[0], 0, kGreetedFlag, true);
        UIScene_QueueDialog(scene, &scene->settings->firstPickUpDialog);
    }
    Audio_PlayCueFromTable(g_frontendSounds, kTokenCue);
    char16_t path[kPathSize] = {};
    if (scene->heldTokenSource == kHeldFromPile)
    {
        --scene->tokens[scene->heldTokenColour].count;
        JinjoBingo_c_UpdateTokenCountText(scene, scene->heldTokenColour);
    }
    WString_Printf(path, kPathSize, u"tex://jinjotoken%s", kTokenColourNames[scene->heldTokenColour]);
    for (int32_t row = 0; row < kBingoRows; ++row)
    {
        for (int32_t column = 0; column <= row; ++column)
        {
            BingoSquare* const square = Square(scene, row, column);
            const bool takes = !square->state && square->colour == scene->heldTokenColour;
            XuiSend_XM_CONTROL_SET_ENABLE(square->object, takes);
            if (square->isVisualSetUp)
                XuiImageElement_SetImagePath(square->tokenOverImage, path);
            if (square->isVisualSetUp)
                XuiImageElement_SetImagePath(square->tokenOverlayImage, takes ? u"" : scene->crossTexturePath);
        }
    }
    for (int32_t colour = 0; colour < kJinjos; ++colour)
        XuiControl_XuiMessage(scene->tokens[colour].button, 0);
    JinjoBingo_c_UpdateButtonPrompts(scene, nullptr);
}

// 0x825D26E8. A finished column pays its notes, a finished row unlocks its block set; both only once Update set
// the squares up.
void JinjoBingo_c_CheckCompletedLines(JinjoBingo* scene, uint8_t row, uint8_t column)
{
    Profile* const first = g_session.players[0];
    if (ColumnDone(scene, column))
    {
        if (column < kMarkedColumns)
        {
            for (int32_t i = 0; i < kBingoRows; ++i)
                MarkDone(scene->squares[i][column]);
        }
        if (scene->areSquaresSetUp)
        {
            const int32_t notes = scene->settings->columnNotes[column];
            if (notes)
            {
                UIScene_QueueDialog(scene, &scene->settings->columnPrizeDialog);
                Player_AwardAchievement(first, kLineAchievement);
                Player_AddNotes(first, notes, 0, 0);
                PlayPrizeCue(scene);
            }
        }
        NoteLineDone();
    }
    if (!RowDone(scene, row))
        return;
    if (row > kMarkedRowsFrom)
    {
        for (int32_t i = 0; i < kBingoRows; ++i)
            MarkDone(scene->squares[row][i]);
    }
    if (scene->areSquaresSetUp)
    {
        const uint32_t flag = FlagIndex(scene->settings->rowPrizeFlagNames[row]);
        if (flag)
        {
            Unlockables_UnlockBlockSet(&World(scene)->level->display->unlockedBlocks, flag, 1);
            PlayPrizeCue(scene);
            UIScene_QueueDialog(scene, &scene->settings->rowPrizeDialog);
            Player_AwardAchievement(first, kLineAchievement);
        }
    }
    NoteLineDone();
}

// 0x825D2A10
bool JinjoBingo_c_FindSquare(const JinjoBingo* scene, void* control, uint8_t* row, uint8_t* column)
{
    for (int32_t i = 0; i < kBingoRows; ++i)
    {
        for (int32_t j = 0; j <= i; ++j)
        {
            void* const square = scene->squares[i][j];
            if (XuiHandleIsValid(square) && control == square)
            {
                *row = static_cast<uint8_t>(i);
                *column = static_cast<uint8_t>(j);
                return true;
            }
        }
    }
    return false;
}

// 0x825D2AB0. Squares holding a token are checked, and each pile is checked while it has any.
void JinjoBingo_ClearHeldToken(JinjoBingo* scene)
{
    scene->heldTokenSource = kHeldNone;
    scene->heldTokenColour = 0;
    scene->heldTokenSquare = nullptr;
    if (!scene->areSquaresSetUp)
        return;
    JinjoBingo_c_UpdateTokenCountText(scene, kAllColours);
    for (int32_t row = 0; row < kBingoRows; ++row)
    {
        for (int32_t column = 0; column <= row; ++column)
        {
            void* const handle = scene->squares[row][column];
            BingoSquare* const square = BingoSquare_FromHandle(handle);
            if (square->isVisualSetUp)
                XuiImageElement_SetImagePath(square->tokenOverImage, u"");
            if (square->isVisualSetUp)
                XuiImageElement_SetImagePath(square->tokenOverlayImage, u"");
            XuiControl_XuiMessage(handle, square->state == kHolding);
        }
    }
    for (int32_t colour = 0; colour < kJinjos; ++colour)
        XuiControl_XuiMessage(scene->tokens[colour].button, scene->tokens[colour].count);
    JinjoBingo_c_UpdateButtonPrompts(scene, nullptr);
}

// 0x825D2BC0
void JinjoBingo_c_UpdateTokenCountText(JinjoBingo* scene, int32_t colour)
{
    char16_t text[kNameSize] = {};
    const int32_t start = colour == kAllColours ? 0 : colour;
    const int32_t end = colour == kAllColours ? kJinjos : colour + 1;
    for (int32_t i = start; i < end; ++i)
    {
        WString_Printf(text, kNameSize, u"x %i", scene->tokens[i].count);
        XuiTextElement_SetText(scene->tokens[i].countText, text);
    }
}

// 0x825D2C70. Without a valid control it asks the scene for its current one; the first prompt dims while that's
// disabled.
int32_t JinjoBingo_c_UpdateButtonPrompts(JinjoBingo* scene, void* control)
{
    if (!XuiHandleIsValid(control))
    {
        XuiMessage message{};
        XuiCurrentItemData data{};
        XuiMessage_InitGetCurrentItem(&message, &data);
        XuiSendMessage(scene->object, &message);
        control = data.control;
    }
    char16_t text[kPathSize] = {};
    const uint32_t colour = XuiControlIsEnabled(control) ? kTextEnabled : kTextDisabled;
    const bool held = scene->heldTokenSource != kHeldNone;
    GameText_GetButtonMenu(held ? "JinjoBingo_placetoken" : "JinjoBingo_pickuptoken", text, kPathSize, 1);
    XuiTextElement_SetText(scene->acceptText, text);
    XuiElement_SetTextColor(&scene->acceptText, colour);
    GameText_GetButtonMenu(held ? "JinjoBingo_droptoken" : "back", text, kPathSize, 1);
    XuiTextElement_SetText(scene->cancelText, text);
    return 1;
}

// 0x825D2DF8
void JinjoBingo_c_RegisterClasses()
{
    const auto registerClass = [](const char16_t* name, const char16_t* base, int32_t (*create)(void*, void**),
                                  int32_t (*destroy)(void*)) {
        XuiClassInfo info{};
        info.name = name;
        info.baseName = base;
        info.objectProc = XuiCpp_ObjectProc;
        info.create = create;
        info.destroy = destroy;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
    };
    registerClass(u"JinjoBingo_c", u"XuiScene", JinjoBingo_c_CreateInstance, XuiCppScene_DestroyInstance);
    g_jinjoBingoClass = XuiFindClass(u"JinjoBingo_c");
    g_jinjoBingoSceneClass = XuiFindClass(u"XuiScene");
    registerClass(u"BingoSquare", u"XuiCheckbox", BingoSquare_CreateInstance, XuiCppControl_DestroyInstance);
    g_bingoSquareClass = XuiFindClass(u"BingoSquare");
    g_bingoCheckboxClass = XuiFindClass(u"XuiCheckbox");
}

// 0x825D2FC8. Makes the message the parent's notify 6, with the square's number and state as its data.
void BingoSquare_InitNotifyMessage(XuiMessage* message, XuiNotifyData* notify, BingoSquareNotify* data,
                                     void* source, uint8_t number, int32_t state)
{
    XuiMsgInit_XM_NOTIFY(message, notify, source);
    XuiNotify_AttachItemCheckData(notify, data);
    data->number = number;
    data->state = state;
}

void* BingoSquare::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void BingoSquare::operator delete(void* block)
{
    Mem_Free(block);
}

// The vtable holds UIScene's ObjectProc, which hands the message to HandleMessage.
int32_t BingoSquare::ObjectProc(XuiMessage* message)
{
    return HandleMessage(message);
}

// 0x825D3090. Message 2001 sets its state.
int32_t BingoSquare::HandleMessage(XuiMessage* message)
{
    if (message->id == kMessageSetCheck)
        return BingoSquare_SetPlacedState(this, *static_cast<const int32_t*>(message->payload), &message->isHandled);
    return 0;
}

// 0x825D30C8
BingoSquare::~BingoSquare() = default;

// 0x825D3110. A token placed sets the square's progress flag, one taken off clears it; set up, the square tells
// its parent.
int32_t BingoSquare_SetPlacedState(BingoSquare* square, int32_t state, int32_t* handled)
{
    Profile* const first = g_session.players[0];
    square->state = state;
    if (square->colour < kJinjos)
    {
        if (state)
        {
            Player_SetProgressFlag(first, 3, square->number - 1, true);
        }
        else if (XuiControl_IsChecked(square->object) && !square->state)
        {
            const uint32_t bit = kProgressSetSizes[1] + kProgressSetSizes[2] + square->number - 1;
            uint8_t& bits = first->progressFlags->data[bit >> 3];
            const uint8_t mask = static_cast<uint8_t>(1 << (bit & 7));
            const uint8_t old = bits;
            bits = static_cast<uint8_t>(old & ~mask);
            if (old & mask)
                Player_NoteProgressTime(first);
        }
    }
    if (square->isVisualSetUp)
    {
        void* parent = nullptr;
        XuiElementGetParent(square->object, &parent);
        XuiMessage message{};
        XuiNotifyData notify{};
        BingoSquareNotify data{};
        BingoSquare_InitNotifyMessage(&message, &notify, &data, square->object, square->number, state);
        XuiSendMessage(parent, &message);
        *handled = message.isHandled;
    }
    return 0;
}

// 0x825D3250
void BingoSquare_SetupVisual(BingoSquare* square)
{
    void* visual = nullptr;
    XuiControlGetVisual(square->object, &visual);
    XuiElementGetChildById(visual, u"tokenPlacedImage", &square->tokenPlacedImage);
    XuiElementGetChildById(visual, u"tokenOverImage", &square->tokenOverImage);
    XuiElementGetChildById(visual, u"squareNumberText", &square->squareNumberText);
    XuiElementGetChildById(visual, u"backgroundImage", &square->backgroundImage);
    XuiElementGetChildById(visual, u"activebackgroundImage", &square->activeBackgroundImage);
    XuiElementGetChildById(visual, u"tokenOverlayImage", &square->tokenOverlayImage);
    char16_t path[kPathSize] = {};
    WString_Printf(path, kPathSize, u"tex://jinjobingo_background%s", kSquareColourNames[square->colour]);
    XuiImageElement_SetImagePath(square->backgroundImage, path);
    WString_Printf(path, kPathSize, u"tex://jinjobingo_activebackground%s", kSquareColourNames[square->colour]);
    XuiImageElement_SetImagePath(square->activeBackgroundImage, path);
    if (square->colour != kFree)
    {
        char16_t number[kNameSize];
        WString_Printf(number, kNameSize, u"%i", square->number);
        XuiTextElement_SetText(square->squareNumberText, number);
    }
    square->isVisualSetUp = 1;
}

// 0x825D33A8
void BingoSquare_ShowAsFree(BingoSquare* square)
{
    char16_t path[kPathSize] = {};
    WString_Printf(path, kPathSize, u"tex://jinjobingo_background%s", kSquareColourNames[kFree]);
    XuiImageElement_SetImagePath(square->backgroundImage, path);
    WString_Printf(path, kPathSize, u"tex://jinjobingo_activebackground%s", kSquareColourNames[kFree]);
    XuiImageElement_SetImagePath(square->activeBackgroundImage, path);
    XuiTextElement_SetText(square->squareNumberText, u"");
    if (square->isVisualSetUp)
        XuiImageElement_SetImagePath(square->tokenPlacedImage, u"");
}
