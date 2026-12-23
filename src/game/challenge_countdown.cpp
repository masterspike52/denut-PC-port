#include "game/challenge_countdown.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/vector_constants.h"
#include "game/achievements.h"
#include "game/anim_clip.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/camera.h"
#include "game/content_albums.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/ingame_view.h"
#include "game/leaderboard.h"
#include "game/level_script.h"
#include "game/live_challenges.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/mp_objectives.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/pause.h"
#include "game/profiles.h"
#include "game/replay_download.h"
#include "game/replay_recorder.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/world_challenges.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xam.h"
#include "libraries/xui.h"

namespace
{
constexpr uint32_t kMessageRender = 0;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kNoDialog = -1;
constexpr uint32_t kTextSize = 2048;
constexpr uint32_t kKeySize = 64;
constexpr uint32_t kTitleSize = 260;
constexpr uint32_t kUploadTextSize = 256;
constexpr const char* kSection = "challengecountdown"; // off_82D8C010[0]
constexpr int32_t kReplayAlbumScene = 31;
constexpr AssetId kLastSlotBlueprint = 1000; // ids up to it are the player's own blueprint slots
constexpr int32_t kStateAlbum = 10;           // the replay album is up to pick a slot
constexpr int32_t kLastAwardStep = 16;
constexpr float kResultsSeconds = 2.5f;       // flt_82104B04
constexpr float kAwardTimeScale = 0.0001f;    // flt_82100058, a time counter's units in seconds
constexpr uint32_t kFlagFirstJiggy = 0x1AB;
constexpr uint32_t kFlagFirstNotes = 0x1AC;
constexpr uint32_t kFlagFirstTimeTrophy = 0x1AD;
constexpr uint32_t kFlagLastJiggy = 0x2F6;
constexpr uint32_t kAchievementLastJiggy = 13;
constexpr int32_t kCounterTimeTrophies = 0x40;

// The XUI elements, by their Xbox offsets in the scene.
constexpr uint32_t kMainText = 0xC0;
constexpr uint32_t kWorldName = 0xC4;
constexpr uint32_t kChallengeName = 0xC8;
constexpr uint32_t kStyleName = 0xCC;
constexpr uint32_t kScreenTitleText = 0xD0;
constexpr uint32_t kScoreTimeTitle = 0xD4;
constexpr uint32_t kScoreTimeText = 0xD8;
constexpr uint32_t kBestScoreTimeTitle = 0xDC;
constexpr uint32_t kBestScoreTimeText = 0xE0;
constexpr uint32_t kSeparator = 0xE4;
constexpr uint32_t kRatingIcons = 0xE8;     // notes, jiggy, time trophy
constexpr uint32_t kBestRatingIcons = 0xF4; // likewise
constexpr uint32_t kNotesIcon = 0x100;
constexpr uint32_t kJiggyIcon = 0x104;
constexpr uint32_t kTTIcon = 0x108;
constexpr uint32_t kNotesIconLabel = 0x10C;
constexpr uint32_t kJiggyIconLabel = 0x110;
constexpr uint32_t kTTIconLabel = 0x114;
constexpr uint32_t kContinueIcon = 0x118;
constexpr uint32_t kContinueButton = 0x11C;
constexpr uint32_t kContinueText = 0x120;
constexpr uint32_t kSaveReplayIcon = 0x124;
constexpr uint32_t kSaveReplayButton = 0x128;
constexpr uint32_t kSaveReplayText = 0x12C;
constexpr uint32_t kViewReplayIcon = 0x130;
constexpr uint32_t kViewReplayButton = 0x134;
constexpr uint32_t kViewReplayText = 0x138;
constexpr uint32_t kToggleResultsIcon = 0x13C;
constexpr uint32_t kToggleResultsButton = 0x140;
constexpr uint32_t kToggleResultsText = 0x144;
constexpr uint32_t kBackButtonIcon = 0x148;
constexpr uint32_t kBackButtonText = 0x14C;
constexpr uint32_t kDeviceSelectIcon = 0x150;
constexpr uint32_t kDeviceSelectButton = 0x154;
constexpr uint32_t kDeviceSelectText = 0x158;
constexpr uint32_t kReplayBackIcon = 0x15C;
constexpr uint32_t kReplayBackText = 0x164;
constexpr uint32_t kReplayQuitIcon = 0x168;
constexpr uint32_t kReplayQuitText = 0x170;
constexpr uint32_t kReplayRepeatIcon = 0x174;
constexpr uint32_t kReplayRepeatText = 0x17C;
constexpr uint32_t kLeaderboard = 0x180;
constexpr uint32_t kLeaderboardErrorText = 0x188;

void*& El(ChallengeCountdown* scene, uint32_t offset)
{
    return scene->elements[(offset - kMainText) / 4];
}

void Show(ChallengeCountdown* scene, uint32_t offset, bool show)
{
    XuiElementSetShow(El(scene, offset), show ? 1 : 0);
}

void Opaque(ChallengeCountdown* scene, uint32_t offset)
{
    Common_util_821E81A0(El(scene, offset), 1.0f);
}

void Enable(ChallengeCountdown* scene, uint32_t offset, bool enable)
{
    XuiSend_XM_CONTROL_SET_ENABLE(El(scene, offset), enable ? 1 : 0);
}

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

// The player's avatar, or null when the player isn't a local one.
Entity* PlayerAvatar(const Profile* player)
{
    if (!player || player->isAI || static_cast<uint32_t>(player->padIndex) >= 4)
        return nullptr;
    return g_uiWorld->players[player->padIndex].entity;
}

// The first type 1 record, or null at a type 0 record that ends the list.
const ChallengeGameRecord* FindType1(const ChallengeGameRecord* record)
{
    for (; record; record = reinterpret_cast<const ChallengeGameRecord*>(
                       reinterpret_cast<const uint8_t*>(record) + record->size))
    {
        if (!record->type)
            break;
        if (record->type == 1)
            return record;
    }
    return nullptr;
}

// The player's game flag; the Xbox doesn't check the player.
bool HasFlag(const Profile* player, uint32_t flag)
{
    return (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

// The score of a score challenge, else the time, of the player's value.
float PlayerResult(const WorldLevel* level, const ChallengePlayerScores& value)
{
    const bool byScore = level->gameRecords && FindType1(level->gameRecords)->rankMode;
    return byScore ? static_cast<float>(value.score) : value.time;
}

// The time shown for t seconds: what's left of the record's limit when it has one.
float ShownTime(float limit, float t)
{
    return limit != 0.0f ? limit - t : t;
}

// The current script; with a world but no level the Xbox reads offset 0x1D0 of nothing.
const LevelScript* Script()
{
    GameWorld* const world = g_uiWorld ? g_uiWorld
                                                    : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
    if (!world)
        return Level_CurrentScript();
    return world->level ? &world->level->script : nullptr;
}

// The Xbox prints "<section>_<text>" into 64 bytes with "%s_%ls"; the texts are ASCII, narrowed one by one here.
void LocalizeText(void* element, char16_t* text)
{
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = Common_util_82A257D0(element); *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    text[0] = 0;
    GameText_GetIngame(key.c_str(), text, kTextSize, 1);
    Common_util_82A25780(element, text);
}

// The text of a score, never below 0, or of a time with two decimals.
void FormatResult(char16_t* text, bool byScore, float value, float limit)
{
    if (byScore)
    {
        WString_Printf(text, kTextSize, u"%d", std::max(static_cast<int32_t>(value), 0));
        return;
    }
    char time[kTextSize] = {};
    String_AppendTimeMinSec(time, kTextSize, ShownTime(limit, value), 2);
    WString_Printf(text, kTextSize, u"%hs", time);
}

// The script allows replays, the player is the first one and neither a guest nor isSignedOut's, and it isn't the demo.
bool CanSaveReplay(const Profile* player)
{
    return Level_CurrentScript_wrapper(nullptr) && player == g_session.players[0] && !g_demoFlag[0] &&
           !player->isGuest && !player->isSignedOut;
}

// Whether the board's player may see the leaderboard toggle: in state 4 with a board read, online and idle.
bool CanToggleResults(ChallengeCountdown* scene, const Profile* player)
{
    return scene->state == 4 && scene->leaderboardWasPicked && player && (player->multiplayerPrivilege == 2 || player->multiplayerPrivilege == 1) &&
           !scene->leaderboard->state;
}

void QueueAwardDialog(RingQueueHolder* queue, ChallengeCountdown* scene, Profile* player, const char* name)
{
    AssetId id;
    NamedAssets_Find(name, &id);
    scene->awardDialog = Common_util_823F0890(queue, &id, nullptr, player, "", 1, nullptr, 0, nullptr, 0, 0, 0, 0);
}

// True while the award dialog plays or the notes display is up.
bool AwardBusy(RingQueueHolder* queue, ChallengeCountdown* scene, Profile* player)
{
    if (scene->awardDialog != kNoDialog && Dialog_FindById(queue, scene->awardDialog))
        return true;
    return IngameView_GetNotesDisplayScene(g_app->layoutStack, player) != nullptr;
}

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// The poses the log's player computed go to its model's bones, or to the shared ones.
void ApplyPose(ChallengeCountdown* scene)
{
    auto* const bones = static_cast<EntityBones*>(scene->logModel->boneSlots[0]);
    AnimPlayer_ApplyToModel(scene->logAnimPlayer, bones->hasNoBones ? nullptr : bones->matrices);
}

// Closes the saving box and tells the player how the save went.
void ShowSavingDone(ChallengeCountdown* scene, Profile* player)
{
    auto saved = std::make_unique<char16_t[]>(kTextSize);
    auto failed = std::make_unique<char16_t[]>(kTextSize);
    saved[0] = 0;
    failed[0] = 0;
    uint32_t box = scene->savingBoxScene;
    App_CloseScene(g_app, &box, 0);
    scene->savingBoxScene = kNoScene;
    Replay_GetSavingTexts(nullptr, saved.get(), failed.get(), nullptr, kTextSize);
    const char16_t* const text = scene->replaySaveState == 3 ? saved.get() : failed.get();
    Common_util_8255A9D8(player, text, "replay_saving_done_button", nullptr, nullptr, 0, nullptr, nullptr);
    scene->replaySaveState = 0;
}
} // namespace

// 0x825A5A30
int32_t ChallengeCountdown_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new ChallengeCountdown();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825A5B78
ChallengeCountdown::ChallengeCountdown() : UIScene(54)
{
}

// 0x825A5CA0 is ChallengeCountdown's deleting dtor: the body below, then Mem_Free.
// 0x825A5CF0. Closes the replay album if it's still up.
ChallengeCountdown::~ChallengeCountdown()
{
    if (albumScene == kNoScene)
        return;
    App_CloseScene(g_app, &albumScene, 1);
    albumScene = kNoScene;
}

// 0x825A5AB0. Moving along the leaderboard picks its row; render draws the log over the scene.
int32_t ChallengeCountdown::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
        {
            if (notify->source == El(this, kLeaderboard))
            {
                Leaderboard_SelectRowOrLoadPage(leaderboard, *static_cast<const int32_t*>(notify->payload));
                Audio_PlayCueFromTable(g_frontendSounds, 2);
            }
            return 0;
        }
    }
    if (message->id != kMessageRender)
        return UIScene::ProcessMessage(message);
    if (isReady)
        UIScene_SkipRender(this, &message->isHandled);
    else
        message->isHandled = 1;
    if (message->isHandled)
        return 0;
    return ChallengeCountdown_c_RenderLogTransition(this, &message->isHandled);
}

// 0x825A5D68. Finds the elements, sets the log up, and fills in the challenge, the player's result and their best
// with its rating; in state 4 it also points the leaderboard at the challenge.
int32_t ChallengeCountdown::OnInit(const void* data)
{
    static constexpr struct
    {
        uint32_t offset;
        const char16_t* id;
    } kChildren[] = {
        {kMainText, u"mainText"},
        {kWorldName, u"worldName"},
        {kChallengeName, u"challengeName"},
        {kStyleName, u"styleName"},
        {kScreenTitleText, u"screenTitleText"},
        {kScoreTimeTitle, u"scoreTimeTitle"},
        {kScoreTimeText, u"scoreTimeText"},
        {kBestScoreTimeTitle, u"bestScoreTimeTitle"},
        {kBestScoreTimeText, u"bestScoreTimeText"},
        {kSeparator, u"separator"},
        {kRatingIcons, u"ratingNotesIcon"},
        {kRatingIcons + 4, u"ratingJiggyIcon"},
        {kRatingIcons + 8, u"ratingTTIcon"},
        {kBestRatingIcons, u"bestRatingNotesIcon"},
        {kBestRatingIcons + 4, u"bestRatingJiggyIcon"},
        {kBestRatingIcons + 8, u"bestRatingTTIcon"},
        {kNotesIcon, u"notesIcon"},
        {kJiggyIcon, u"jiggyIcon"},
        {kTTIcon, u"TTIcon"},
        {kNotesIconLabel, u"notesIconLabel"},
        {kJiggyIconLabel, u"jiggyIconLabel"},
        {kTTIconLabel, u"ttIconLabel"},
        {kLeaderboard, u"leaderboard"},
        {kLeaderboardErrorText, u"leaderboardErrorText"},
        {kContinueIcon, u"continueIcon"},
        {kContinueButton, u"continueButton"},
        {kContinueText, u"continueText"},
        {kSaveReplayIcon, u"saveReplayIcon"},
        {kSaveReplayButton, u"saveReplayButton"},
        {kSaveReplayText, u"saveReplayText"},
        {kViewReplayIcon, u"viewReplayIcon"},
        {kViewReplayButton, u"viewReplayButton"},
        {kViewReplayText, u"viewReplayText"},
        {kToggleResultsIcon, u"toggleResultsIcon"},
        {kToggleResultsButton, u"toggleResultsButton"},
        {kToggleResultsText, u"toggleResultsText"},
        {kDeviceSelectIcon, u"deviceSelectIcon"},
        {kDeviceSelectButton, u"deviceSelectButton"},
        {kDeviceSelectText, u"deviceSelectText"},
        {kReplayBackIcon, u"replayBackIcon"},
        {kReplayBackText, u"replayBackText"},
        {kReplayQuitIcon, u"replayQuitIcon"},
        {kReplayQuitText, u"replayQuitText"},
        {kReplayRepeatIcon, u"replayRepeatIcon"},
        {kReplayRepeatText, u"replayRepeatText"},
        {kBackButtonIcon, u"backButtonIcon"},
        {kBackButtonText, u"backButtonText"},
    };
    constexpr int32_t kNoRating = 4;
    constexpr int32_t kBestNotes = 3;
    constexpr int32_t kBestJiggy = 2;
    constexpr int32_t kBestTimeTrophy = 0;

    const auto* const params = static_cast<const ChallengeCountdownParams*>(data);
    auto text = std::make_unique<char16_t[]>(kTextSize);
    text[0] = 0;
    for (const auto& child : kChildren)
        XuiElementGetChildById(object, child.id,
                               child.offset == kLeaderboardErrorText ? &leaderboardErrorText : &El(this, child.offset));

    WorldLevel* const level = g_uiWorld->level;
    AssetId replayGame = 0;
    const AssetId* game = &level->gameId;
    if (params->state == 9 || params->state == 8 || params->state == 7)
    {
        replayGame = params->replayGame;
        game = &replayGame;
    }
    usesSceneStacks = 1;
    Common_util_823F0CC0(level->dialogQueue, params->player);
    replaySaveState = 0;
    resultsShowLeaderboard = 0;
    resultsPage = 4;
    couldSaveReplay = 0;
    ChallengeCountdown_c_LocalizeTexts(this);
    this->player = params->player;
    endCallback = params->onDone;
    this->world = params->context;
    unk21C = params->unk20;
    endsByItself = params->endsByItself;
    logIsEntering = 0;
    logIsLeaving = 0;
    NamedAssets_Find("transition_log_appear", &logAppearAnim);
    NamedAssets_Find("transition_log_disappear", &logDisappearAnim);
    AssetId model;
    NamedAssets_Find("transition_logmodel", &model);
    logAnimation = nullptr;
    logModel = ModelInstance_Create(&model, 0, nullptr, nullptr);
    logAnimPlayer = AnimPlayer_Create(logModel);
    resultIsScore = params->isScore;
    result = params->result;
    gameCounter = 0;
    rewardCount = 0;
    notesFlag = 0;
    awardStepDelay = 0.0f;
    jiggyFlag = 0;
    stepTimer = 0.25f;
    timeTrophyFlag = 0;
    resultsDelay = 0.0f;
    bestResult = 0;
    bestRating = kNoRating;
    awardStep = 0;
    skipsAwardWaits = 0;
    this->rating = params->rating;
    unk194 = params->rating;
    awardsAreRunning = 0;
    uploadStep = 0;
    replay = nullptr;
    replaySize = 0;
    blueprint = nullptr;
    blueprintSize = 0;
    uploadsReplay = 0;
    uploadStarted = 0;
    replayWasSent = 0;
    attachesBlueprint = 0;
    attachWasAnswered = 0;
    leaderboard = nullptr;
    Class82159308_shared(this, false);
    ChallengeCountdown_c_SetState(this, params->state);
    stateBeforeAlbum = state;

    if (params->state == 4 || params->state == 5)
    {
        ++PlayerAvatar(params->player)->body->noInputCount;
        holdsAvatar = 1;
        Common_util_82383B88(&g_uiWorld->holds, 0xFFFF, 0);
    }
    if (params->state == 4)
    {
        void* const list = El(this, kLeaderboard);
        if (!g_leaderboardClass)
        {
            g_leaderboardClass = XuiFindClass(u"Leaderboard");
            g_leaderboardBaseClass = XuiFindClass(u"XuiList");
        }
        void* board = nullptr;
        XuiCpp_InstanceFromHandle(list, &board);
        leaderboard = static_cast<Leaderboard*>(board);
        Profile* const player = ScenePlayer(this);
        leaderboard->pad = userIndex;
        leaderboard->playerXuid = ScenePlayer(this)->xuid;
        leaderboard->noEntriesText = leaderboardErrorText;
        leaderboard->filterText = nullptr;
        leaderboard->buttonBarScene = kNoScene;
        leaderboard->allowsReplays = 0;
        int32_t world = 0;
        int32_t act = 0;
        int32_t challenge = 0;
        Class82159308_util_824A2338(game, &world, &act, &challenge);
        if (player && (player->multiplayerPrivilege == 2 || player->multiplayerPrivilege == 1))
        {
            Leaderboard_SelectBoard(leaderboard, world, act, challenge, false);
            leaderboardWasPicked = 1;
        }
    }

    if (g_isOnline)
    {
        Common_util_82A25780(El(this, kStyleName), Multiplayer_Get()->gameName.c_str());
    }
    else
    {
        GameText_GetChallenge(static_cast<const char*>(params->nameKey), text.get(), kTextSize, 1);
        Common_util_82A25780(El(this, kStyleName), text.get());
    }

    timeLimit = 0.0f;
    lowerIsBetter = 1;
    int32_t best = -1;
    if (game && *game)
    {
        void* const asset = Asset_Get(game, 1);
        if (asset)
        {
            const auto* const records = static_cast<const ChallengeGameRecord*>(asset);
            const ChallengeGameRecord* const record = FindType1(records);
            gameCounter = WorldChallenges_FindGameCounter(record->winCounterName);
            rewardCount = record->jiggyCount;
            notesFlag = static_cast<uint32_t>(WorldChallenges_FindNormalFlag(records));
            jiggyFlag = static_cast<uint32_t>(Common_util_823E93A0(records));
            timeTrophyFlag = static_cast<uint32_t>(Common_util_823E9420(records));
            timeLimit = record->timeLimit;
            lowerIsBetter = record->lowerIsBetter;
            if (!record->awardsBingoCard && !record->hidesBestScore)
            {
                if (notesFlag && HasFlag(this->player, notesFlag))
                {
                    Opaque(this, kNotesIcon);
                    best = 0;
                    bestRating = kBestNotes;
                }
                if (jiggyFlag && HasFlag(this->player, jiggyFlag))
                {
                    Opaque(this, kJiggyIcon);
                    best = 1;
                    bestRating = kBestJiggy;
                }
                if (timeTrophyFlag && HasFlag(this->player, timeTrophyFlag))
                {
                    Opaque(this, kTTIcon);
                    best = 2;
                    bestRating = kBestTimeTrophy;
                }
                if (best > -1)
                {
                    const int32_t value = this->player->counters[WorldChallenges_FindGameCounter(record->bestResultCounterName)];
                    bestResult = value;
                    if (params->isScore)
                        WString_Printf(text.get(), kTextSize, u"%d", std::max(value, 0));
                    else
                        FormatResult(text.get(), false,
                                     static_cast<float>(static_cast<uint32_t>(value)) * kAwardTimeScale, timeLimit);
                    Common_util_82A25780(El(this, kBestScoreTimeText), text.get());
                }
            }
            const char* style = nullptr;
            if (g_isOnline)
            {
                Common_util_82A25780(El(this, kWorldName), Multiplayer_Get()->worldName.c_str());
                const uint32_t kind = Class82159308_util_824B2008();
                if (!kind)
                    style = g_liveGameTypes.vehicleTypeZeroKey;
                else if (kind == 1)
                    style = g_liveGameTypes.vehicleTypeOneKey;
            }
            else
            {
                GameText_GetChallenge(record->worldNameKey, text.get(), 80, 1);
                Common_util_82A25780(El(this, kWorldName), text.get());
                style = record->styleKey;
            }
            GameText_GetChallenge(style, text.get(), 80, 1);
            Common_util_82A25780(El(this, kChallengeName), text.get());
            Asset_Release(asset);
        }
    }

    if (params->isScore)
    {
        GameText_GetChallenge("scoretitle", text.get(), kTextSize, 1);
        Common_util_82A25780(El(this, kScoreTimeTitle), text.get());
        WString_Printf(text.get(), kTextSize, u"%d", static_cast<int32_t>(params->result));
        Common_util_82A25780(El(this, kScoreTimeText), text.get());
        GameText_GetChallenge("bestscoretitle", text.get(), kTextSize, 1);
    }
    else
    {
        GameText_GetChallenge("timetitle", text.get(), kTextSize, 1);
        Common_util_82A25780(El(this, kScoreTimeTitle), text.get());
        char time[kTextSize] = {};
        String_AppendTimeMinSec(time, kTextSize, ShownTime(timeLimit, params->result), 2);
        WString_Printf(text.get(), kTextSize, u"%hs", time);
        Common_util_82A25780(El(this, kScoreTimeText), text.get());
        GameText_GetChallenge("besttimetitle", text.get(), kTextSize, 1);
    }
    Common_util_82A25780(El(this, kBestScoreTimeTitle), text.get());

    const int32_t rating = std::max(params->rating, 1);
    // The Xbox shows the icon one past the one the loop below leaves sized; a rating of 3 shows a best icon.
    if (params->rating < 4)
        XuiElementSetShow(El(this, kRatingIcons + 4 * static_cast<uint32_t>(rating)), 1);
    XuiSend_XM_GET_BOUNDS(El(this, kBestRatingIcons), &ratingIconWidth, &ratingIconHeight);
    const int32_t kept = state == 4 ? 3 - rating : -1;
    for (int32_t i = 0; i < 3; ++i)
    {
        if (best != i)
            XuiElementSetBounds(El(this, kBestRatingIcons + 4 * i), 0.0f, 0.0f);
        if (kept != i)
            XuiElementSetBounds(El(this, kRatingIcons + 4 * i), 0.0f, 0.0f);
    }

    GameText_GetIngame("winscreenstate0", text.get(), kTextSize, 1);
    Common_util_82A25780(El(this, kScreenTitleText), text.get());
    Show(this, kBackButtonText, false);
    Show(this, kBackButtonIcon, false);
    return 1;
}

// 0x825A6BC0. Lets the avatar go, closes the saving box, drops the upload's transfer and buffers, stops the award
// dialog and lets the log go.
void ChallengeCountdown::vf5()
{
    if (holdsAvatar && g_uiWorld)
    {
        --PlayerAvatar(ScenePlayer(this))->body->noInputCount;
        Common_util_82383B88(&g_uiWorld->holds, 0xFFFF, 1);
    }
    if (savingBoxScene != kNoScene)
    {
        uint32_t box = savingBoxScene;
        App_CloseScene(g_app, &box, 0);
        savingBoxScene = kNoScene;
    }
    LeaderboardUpload* const upload = Common_util_821BCFB8();
    if (ReplayTransfer* const transfer = upload->transfer)
    {
        if (transfer->state == 1)
        {
            XCancelOverlapped(&transfer->overlapped);
            transfer->overlapped = XOverlapped{};
            transfer->state = 0;
        }
        Mem_Free(upload->transfer);
        upload->transfer = nullptr;
    }
    if (upload->buffer)
    {
        Mem_Free(upload->buffer);
        upload->buffer = nullptr;
        upload->bufferSize = 0;
    }
    if (replay)
    {
        Mem_Free(replay);
        replay = nullptr;
        replaySize = 0;
    }
    if (blueprint)
    {
        Asset_Release(blueprint);
        blueprint = nullptr;
        blueprintSize = 0;
    }
    if (awardDialog != kNoDialog && g_uiWorld)
        Dialog_StopCurrent(g_uiWorld->level->dialogQueue, awardDialog);
    ++g_keepAliveBlockCount;
    if (logAnimPlayer)
    {
        delete logAnimPlayer;
        logAnimPlayer = nullptr;
    }
    if (logModel)
    {
        DelayedRelease_Schedule(logModel);
        logModel = nullptr;
    }
    --g_keepAliveBlockCount;
}

// 0x825A75C8. Once the log is still: in the results it brightens the prompts, follows the leaderboard, ends by itself
// when asked, runs the upload or the awards and reports a finished save; in the countdown it steps 3, 2, 1, go.
void ChallengeCountdown::vf6(float frameTime)
{
    constexpr float kSavingBoxSeconds = 3.0f;
    if (ChallengeCountdown_c_UpdateLogTransition(this, frameTime) || !this->state || this->state == kStateAlbum || transitionState)
        return;
    Profile* const player = ScenePlayer(this);
    const int32_t state = this->state;
    stepTimer -= frameTime;
    const float left = stepTimer;
    if (state == 4 || state == 6 || state == 5)
    {
        if (!uploadStep)
        {
            for (const uint32_t offset : {kContinueIcon, kContinueText, kViewReplayIcon, kViewReplayText,
                                          kSaveReplayIcon, kSaveReplayText, kToggleResultsIcon, kToggleResultsText,
                                          kDeviceSelectIcon, kDeviceSelectText})
                Opaque(this, offset);
        }
        if (resultsPage)
        {
            if (Leaderboard* const board = leaderboard)
            {
                if (board->state == 3)
                {
                    board->state = 0;
                    Common_util_82A25780(board->noEntriesText, u"");
                    ChallengeCountdown_c_SetWinScreenState(this, 0);
                    leaderboardIsShown = 0;
                }
                else
                {
                    if (leaderboardIsShown && !board->state)
                    {
                        leaderboardIsShown = 0;
                        if (board->rowCount > 0)
                        {
                            Show(this, kContinueText, true);
                            Show(this, kContinueIcon, true);
                        }
                        Show(this, kToggleResultsText, true);
                        Show(this, kToggleResultsIcon, true);
                        char16_t text[kTextSize];
                        GameText_GetButtonMenu("back", text, kTextSize, 1);
                        Common_util_82A25780(El(this, kBackButtonText), text);
                    }
                    if (leaderboard->isDownloading)
                        Leaderboard_UpdateReplayDownload(leaderboard);
                }
            }
        }
        if (endsByItself && stepTimer <= 0.0f)
        {
            if (endCallback)
                endCallback(world, player);
            ChallengeCountdown_c_SetState(this, 0);
        }
        if (uploadStep)
        {
            ChallengeCountdown_c_UpdateLeaderboardUpload(this);
        }
        else
        {
            UIScene* const box = IngameView_GetMsgBoxScene(g_app->layoutStack, player);
            const bool boxShown = box && box->transitionState == 0;
            if (!boxShown && awardsAreRunning)
                UsesStr_first_tt_award(this, frameTime);
        }
        if ((replaySaveState == 3 || replaySaveState == 2) && Time_SinceStartup() - replaySaveTime > kSavingBoxSeconds)
            ShowSavingDone(this, player);
    }
    else if (state == 9)
    {
        if ((replaySaveState == 3 || replaySaveState == 2) && Time_SinceStartup() - replaySaveTime > kSavingBoxSeconds)
            ShowSavingDone(this, player);
    }
    else if (state != 8 && state != 7)
    {
        if (state <= 1)
        {
            if (left <= 0.0f)
                ChallengeCountdown_c_SetState(this, 0);
        }
        else if (left <= 0.0f)
        {
            WorldLevel* const level = g_uiWorld->level;
            ChallengeCountdown_c_SetState(this, state - 1);
            stepTimer = 1.0f;
            if (this->state == 1)
            {
                constexpr int32_t kWorldMessageGo = 247;
                if (g_uiWorld)
                    WorldHook4_util_823E7E90(level, g_uiWorld, 2);
                WorldMessage message;
                WorldMessage_Init(&message, kWorldMessageGo);
                Common_util_8220B828(g_uiWorld, &message);
                WorldMessages_Post(g_uiWorld, &message);
                if (endCallback)
                    endCallback(world, player);
                ChallengeCountdown_c_PlayLogTransitionAnim(this, &logDisappearAnim);
                logIsLeaving = 1;
            }
            else if (g_uiWorld)
            {
                WorldHook4_util_823E7E90(level, g_uiWorld, 1);
            }
        }
    }
}

// 0x825A6DB0. A on the leaderboard shows a gamercard, continue ends (or hurries the awards), the toggle cycles the
// pages, the device button asks for storage and save replay saves, through the album when it's full.
int32_t ChallengeCountdown::vf13(void* source, int32_t, uint8_t)
{
    Profile* const player = ScenePlayer(this);
    if (uploadStep || this->state == kStateAlbum)
        return 1;
    const int32_t state = this->state;
    if (source == El(this, kLeaderboard))
    {
        Leaderboard_ShowSelectedGamerCard(leaderboard, userIndex);
        Audio_PlayCueFromTable(g_frontendSounds, 0);
        return 0;
    }
    if (source == El(this, kContinueButton) && !resultsPage)
    {
        if (state == 4 || state == 5)
        {
            if (awardsAreRunning)
            {
                skipsAwardWaits = 1;
                awardStepDelay = 0.0f;
                NotesDisplay_util(ScenePlayer(this), 1);
            }
            else
            {
                if (endCallback)
                    endCallback(world, player);
                ChallengeCountdown_c_SetState(this, 0);
            }
            return 1;
        }
        if (state != 9)
            return 0;
        // The Xbox hands the callback only its world here.
        if (endCallback)
            endCallback(world, ScenePlayer(this));
        ChallengeCountdown_c_SetState(this, 0);
        return 0;
    }
    if (source == El(this, kToggleResultsButton) && leaderboardWasPicked)
    {
        if (state != 4 || awardsAreRunning || leaderboard->state)
            return 0;
        ChallengeCountdown_c_SetWinScreenState(this, (resultsPage + 1) % 4);
        return 1;
    }
    if (source == El(this, kDeviceSelectButton))
    {
        if ((state == 4 && !awardsAreRunning) || state == 5 || state == 9)
            Player_LoadSave(player, 1, nullptr, 0, 0);
        return 0;
    }
    if (source != El(this, kSaveReplayButton))
        return 0;

    if (resultsPage == 1 || resultsPage == 2 || resultsPage == 3)
    {
        Leaderboard* const board = leaderboard;
        if (board->state == 1)
        {
            board->state = 0;
            if (board->friendsReadRunning)
            {
                Class8214D060_util(Common_util_8226C0B8(), board->friendsReadId);
                board->friendsReadRunning = 0;
            }
            if (board->aroundReadRunning)
            {
                Class8214D060_util(Common_util_8226C0B8(), board->aroundReadId);
                board->aroundReadRunning = 0;
            }
            if (board->topReadRunning)
            {
                Class8214D060_util(Common_util_8226C0B8(), board->topReadId);
                board->topReadRunning = 0;
            }
        }
        ChallengeCountdown_c_SetWinScreenState(this, 0);
        return 0;
    }
    if (resultsShowLeaderboard || ((state != 4 || awardsAreRunning) && state != 5 && state != 9))
        return 0;
    if (stepTimer > 0.0f)
        return 1;

    auto text = std::make_unique<char16_t[]>(kTextSize);
    text[0] = 0;
    if (!Profile_FindLocal_wrapper(player))
    {
        GameText_GetIngame("nostorage", text.get(), kTextSize, 1);
        MessageBox_ShowOneButton(player, reinterpret_cast<void*>(ownerWorld), text.get(), "ok", nullptr, nullptr);
        return 1;
    }
    const LevelScript* script = Script();
    if (!script)
        script = Level_CurrentScript();
    if (script && script->replaySave->recording->isSaving && (this->state == 4 || this->state == 5))
        return 1;
    void* const replay = g_finishedGameReplay;
    const int32_t replaySize = g_finishedGameReplaySize;
    const int32_t thumbnailSize = g_finishedGameThumbnailSize;
    const bool live = this->state == 4 || this->state == 5;
    const uint32_t size = live ? Replay_CalcRecordingSize() : static_cast<uint32_t>(g_finishedGameReplaySize);
    if (!Storage_HasFreeSpace(player, size, 0))
    {
        GameText_GetFrontEnd("storage_nospace", text.get(), kTextSize, 1);
        MessageBox_ShowOneButton(ScenePlayer(this), reinterpret_cast<void*>(ownerWorld), text.get(), "confirm", nullptr,
                                 nullptr);
        return 1;
    }
    Class82159308_util_825AA5B0(this, false, true);
    bool can = live ? (Level_CurrentScript_wrapper(nullptr) && !g_demoFlag[0]) : replay != nullptr;
    can = can && !g_session.players[0]->isGuest && !g_session.players[0]->isSignedOut;
    if (!can)
        return 1;
    ReplayAlbum* const album = ReplayAlbum_Get();
    ReplayAlbum_FindSaved(album);
    if (Array_Count(album->SaveSlotAlbum::usedSlots) >= album->SaveSlotAlbum::slotCount)
    {
        if (g_isReplayAlbumOpen)
            return 0;
        stateBeforeAlbum = this->state;
        ChallengeCountdown_c_SetState(this, kStateAlbum);
        return 0;
    }

    GameText_GetIngame("saving_title", text.get(), kTextSize, 1);
    savingBoxScene = Common_util_8255AE48(player, g_currentWorldSlot ? g_currentWorldSlot->world : nullptr, text.get());
    replaySaveTime = Time_SinceStartup();
    if (this->state == 4 || this->state == 5)
    {
        WorldLevel* const level = g_uiWorld->level;
        const ChallengePlayerScores& value = level->playerScores[Session_LookupPlayerValue(player)];
        const float result = PlayerResult(level, value);
        char16_t title[kTitleSize] = {};
        Challenge_FormatReplayTitle(title);
        const uint32_t place = static_cast<uint32_t>(level->playerScores[Session_LookupPlayerValue(player)].medal);
        if (ReplayAlbum_SaveReplay(album, -1, title, 1, &level->gameId, static_cast<int32_t>(result), place,
                                   ChallengeCountdown_c_OnReplaySaved, this))
        {
            auto failed = std::make_unique<char16_t[]>(kTextSize);
            failed[0] = 0;
            GameText_GetIngame("saving_failed_title", failed.get(), kTextSize, 1);
            Common_util_8255A9D8(ScenePlayer(this), failed.get(), "replay_saving_done_button", nullptr, nullptr, 0,
                                 nullptr, nullptr);
            return 0;
        }
        replaySaveState = 1;
    }
    else
    {
        XSystemTime now;
        GetLocalTime(&now);
        replaySaveState = Class82159308_util_824A53C0(album, -1, g_finishedGameReplayName, &now, thumbnailSize ? g_finishedGameThumbnail : nullptr,
                                             static_cast<uint32_t>(thumbnailSize), replay,
                                             static_cast<uint32_t>(replaySize))
                     ? 2
                     : 3;
    }
    return 0;
}

// 0x825A7B58. Draws the log model over the scene's viewport (its half in split screen) and puts back every device
// state it touched. The Xbox saves the first sampler's texture for all four, so it puts that one on each.
int32_t ChallengeCountdown_c_RenderLogTransition(ChallengeCountdown* scene, int32_t* handled)
{
    constexpr uint32_t kSavedSamplers = 4;
    constexpr float kSplitScreenLowerY = 300.0f;
    *handled = 0;
    D3DDevice* device = g_device;
    D3DViewport saved;
    saved.x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    saved.y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    saved.width = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    saved.height = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    saved.minZ = device->viewport[4];
    saved.maxZ = device->viewport[5];
    void* const pixelShader = device->pixelShader;
    if (pixelShader)
        D3DResource_AddRef(pixelShader);
    void* const vertexShader = device->vertexShader;
    if (vertexShader)
        D3DResource_AddRef(vertexShader);
    D3DVertexDeclaration* const declaration = device->vertexDeclaration;
    if (declaration)
        D3DResource_AddRef(declaration);
    float constants[8][4];
    std::memcpy(constants[0], device->vertexConstant0, sizeof(constants[0]));
    std::memcpy(constants[1], device->vertexConstants1To3, sizeof(device->vertexConstants1To3));
    std::memcpy(constants[4], device->vertexConstant4, sizeof(constants[4]));
    std::memcpy(constants[5], device->vertexConstant5, sizeof(constants[5]));
    std::memcpy(constants[6], device->vertexConstant6, sizeof(constants[6]));
    std::memcpy(constants[7], device->vertexConstant7, sizeof(constants[7]));
    const uint32_t alphaRef = static_cast<uint32_t>(static_cast<int64_t>(device->alphaReference * 255.0f + 0.5f));
    const uint32_t low293C = device->alphaTest & 7;
    const uint32_t low2948 = device->rasterMode & 7;
    const uint32_t bit2934 = (device->depthStencil >> 2) & 1;
    const uint32_t bits2934 = (device->depthStencil >> 4) & 7;
    const uint32_t bit30 = (device->blendEnable >> 30) & 1;
    const uint32_t bit31 = device->blendEnable >> 31;
    const uint32_t saved2E6C = device->depthEnabled;
    void* textures[kSavedSamplers];
    for (void*& texture : textures)
    {
        if (g_device->boundTextures[0])
            D3DResource_AddRef(g_device->boundTextures[0]);
        texture = g_device->boundTextures[0];
    }

    D3DViewport viewport;
    if (CameraSystem_IsSplitScreen())
    {
        float position[2];
        XuiElement_GetAbsolutePosition(El(scene, kMainText), position);
        memcpy_wrapper_822BC888(position[1] >= kSplitScreenLowerY ? 1 : 0, &viewport);
    }
    else
    {
        viewport.x = 0;
        viewport.y = 0;
        viewport.width = g_displaySettings.width;
        viewport.height = g_displaySettings.height;
    }
    viewport.minZ = 1.0f;
    viewport.maxZ = 0.0f;
    D3DDevice_SetViewport(g_device, &viewport);
    if (scene->logModel)
    {
        DrawContext* const context = g_drawContexts[0];
        const Matrix44 savedA4E0 = context->view;
        const Matrix44 savedA560 = context->projection;
        const Vec4 eye = {0.124f, 3.37f, 0.95f, 0.0f}; // unk_82168950
        Class82159308_vf1_helper_825A8010(scene->logModel, context, eye, Vec4{eye.x, eye.y, eye.z - 1.0f, eye.w});
        Class82159308_util_823743A0(context, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                    nullptr, nullptr);
        Common_util_82200498(context, &savedA4E0);
        Common_util_82239C18(context, &savedA560);
    }

    D3DDevice_SetViewport(g_device, &saved);
    D3DDevice_SetPixelShader(g_device, static_cast<D3DPixelShader*>(pixelShader));
    D3DDevice_SetVertexShader(g_device, static_cast<D3DVertexShader*>(vertexShader));
    device = g_device;
    device->vertexDeclaration = declaration;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShaderConstantF(g_device, 0, constants[0], 8, 3ull << 62);
    device = g_device;
    device->depthEnabled = saved2E6C;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? saved2E6C : 0u) << 1) & 2u);
    device->dirtyStates |= 0x20800;
    device = g_device;
    device->depthStencil = (device->depthStencil & ~4u) | (bit2934 << 2);
    device->dirtyStates |= 0x800;
    device = g_device;
    device->depthStencil = (device->depthStencil & ~0x70u) | (bits2934 << 4);
    device->dirtyStates |= 0x20800;
    D3DDevice_SetStateBit30(g_device, bit30);
    D3DDevice_SetStateBit31(g_device, bit31);
    device = g_device;
    device->alphaReference = static_cast<float>(alphaRef) * (1.0f / 255.0f);
    device->dirtyStates |= 0x8000000;
    device = g_device;
    device->alphaTest = (device->alphaTest & ~7u) | low293C;
    device->dirtyStates |= 0x200;
    device = g_device;
    device->rasterMode = (device->rasterMode & ~7u) | low2948;
    device->dirtyStates |= 0x40;
    for (uint32_t i = 0; i < kSavedSamplers; ++i)
    {
        D3DDevice_SetTexture(g_device, i, static_cast<D3DTexture*>(textures[i]), SamplerBit(i));
        if (textures[i])
            D3DResource_Release(textures[i]);
    }
    if (vertexShader)
        D3DResource_Release(vertexShader);
    if (pixelShader)
        D3DResource_Release(pixelShader);
    if (declaration)
        D3DResource_Release(declaration);
    return 0;
}

// 0x825A8010. Game_util_helper_82559790's draw, with the projection's aspect from the device's viewport.
void Class82159308_vf1_helper_825A8010(ModelInstance* model, DrawContext* context, const Vec4& eye,
                                       const Vec4& target)
{
    D3DDevice_Clear(g_device, 0, nullptr, 0x10, 0, 0.0f, 0, false);
    D3DDevice* device = g_device;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x800;
    device->dirtyStates |= 0x20000;
    device = g_device;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x800;
    device->dirtyStates |= 0x20000;

    D3DViewport viewport;
    D3DDevice_GetViewport(g_device, &viewport);
    const float aspect = static_cast<float>(viewport.width) / static_cast<float>(viewport.height);
    const Vec4 direction = {eye.x - target.x, eye.y - target.y, eye.z - target.z, eye.w - target.w};
    const Matrix44 view = Common_util_821DF0D0(eye, direction, Vec4{0.0f, 1.0f, 0.0f, 0.0f});
    float sine = 0.0f;
    float cosine = 0.0f;
    Common_util_82209700(&sine, &cosine, 0.47996557f);
    const float cotangent = cosine / sine;
    const Matrix44 projection = {{{cotangent / aspect, 0.0f, 0.0f, 0.0f},
                                  {0.0f, cotangent, 0.0f, 0.0f},
                                  {0.0f, 0.0f, -1.001001f, -1.0f},
                                  {0.0f, 0.0f, -0.1001001f, 0.0f}}};
    Common_util_82200498(context, &view);
    Common_util_82239C18(context, &projection);

    World_util_822E8338(&model->objectState, 0);
    Class82159308_util(&model->objectState, 0, &view, Matrix4_GetIdentity(), 10.0f, 0, 0xFFFFFFFFu);
    Class82159308_util_824A0F50(context, nullptr);
    constexpr int32_t kModes[] = {4, 8};
    for (const int32_t mode : kModes)
    {
        RenderFrameMessage message = {};
        message.drawContext = context;
        message.drawMode = mode;
        message.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
        message.unk24 = 0.0f;
        Common_util_82373EB8(nullptr, context, mode);
        Common_util_822E4EE0(model, &message, Matrix4_GetIdentity(), 1, 0, -1);
    }
}

// 0x825A8340
bool ChallengeCountdown_c_UpdateLogTransition(ChallengeCountdown* scene, float dt)
{
    if (scene->logModel)
    {
        ModelInstance_Update(scene->logModel, &g_identityMatrix, -1, dt);
        if (scene->logAnimPlayer)
        {
            AnimPlayer_Step(scene->logAnimPlayer, dt);
            AnimPlayer_ComputePose(scene->logAnimPlayer);
            ApplyPose(scene);
            if (!scene->logAnimation || Animation_IsFinished(scene->logAnimation))
            {
                if (scene->logIsEntering)
                {
                    const int32_t state = scene->state;
                    if (state == 4 || state == 5 || state == 6 || state == 9 || state == 8 || state == 7)
                    {
                        Show(scene, kStyleName, true);
                        Show(scene, kWorldName, true);
                        Show(scene, kChallengeName, true);
                        Show(scene, kSeparator, true);
                        if (scene->state != 6)
                            Show(scene, kScreenTitleText, true);
                        switch (scene->state)
                        {
                        case 5:
                            Class82159308_util_825AA5B0(scene, CanSaveReplay(ScenePlayer(scene)), true);
                            break;
                        case 9:
                            Class82159308_vf6_helper_825AA6A8(scene, true);
                            Class82159308_util_825AA5B0(scene, true, true);
                            Show(scene, kToggleResultsIcon, false);
                            Show(scene, kToggleResultsText, false);
                            Enable(scene, kToggleResultsButton, false);
                            Opaque(scene, kContinueIcon);
                            Show(scene, kContinueIcon, true);
                            Opaque(scene, kContinueText);
                            Show(scene, kContinueText, true);
                            Enable(scene, kContinueButton, true);
                            break;
                        case 8:
                        case 7:
                            Class82159308_vf6_helper_825AA6A8(scene, scene->state == 8);
                            Class82159308_util_825AA5B0(scene, false, true);
                            Class82159308_shared(scene, true);
                            Show(scene, kReplayBackIcon, true);
                            Show(scene, kReplayBackText, true);
                            Enable(scene, kContinueButton, false);
                            Show(scene, kContinueIcon, false);
                            Show(scene, kContinueText, false);
                            Enable(scene, kToggleResultsButton, false);
                            Show(scene, kToggleResultsIcon, false);
                            Show(scene, kToggleResultsText, false);
                            break;
                        default:
                            break;
                        }
                    }
                    scene->logIsEntering = 0;
                    scene->logIsGone = 0;
                }
                if (scene->logIsLeaving)
                {
                    scene->logIsLeaving = 0;
                    scene->logIsGone = 1;
                    IngameView_HideCountdown(g_app->layoutStack, ScenePlayer(scene), 0);
                }
                if (!scene->logIsEntering && !scene->logIsLeaving && !scene->logIsGone)
                    g_uiWorld->drawsDepthQuad = 1;
            }
        }
    }
    return scene->logIsLeaving || scene->logIsEntering;
}

// 0x825A86F0. Plays the log's animation at double speed and poses it at its start; true when it's already done.
bool ChallengeCountdown_c_PlayLogTransitionAnim(ChallengeCountdown* scene, const AssetId* anim)
{
    constexpr int32_t kPlayFlags = 0x12;
    AnimRef ref;
    AnimRef_Init(&ref, anim);
    scene->logAnimation = Animation_Create(&ref, 0.0f, 2.0f, 1);
    if (scene->logAnimation)
        AnimPlayer_Play(scene->logAnimPlayer, scene->logAnimation, 0.0f, kPlayFlags);
    AnimPlayer_Step(scene->logAnimPlayer, 0.0f);
    AnimPlayer_ComputePose(scene->logAnimPlayer);
    ApplyPose(scene);
    return scene->logAnimation ? Animation_IsFinished(scene->logAnimation) : false;
}

// 0x825A87B0. Each text element's placeholder names its "challengecountdown_" ingame text.
void ChallengeCountdown_c_LocalizeTexts(ChallengeCountdown* scene)
{
    char16_t text[kTextSize];
    text[0] = 0;
    GameText_GetButtonMenu("ChooseStorageDevice", text, kTextSize, 1);
    Common_util_82A25780(El(scene, kDeviceSelectText), text);
    LocalizeText(El(scene, kToggleResultsText), text);
    LocalizeText(El(scene, kSaveReplayText), text);
    LocalizeText(El(scene, kViewReplayText), text);
    GameText_GetButtonMenu("continue", text, kTextSize, 1);
    Common_util_82A25780(El(scene, kContinueText), text);
    for (const uint32_t offset : {kNotesIconLabel, kJiggyIconLabel, kTTIconLabel, kReplayBackText, kReplayQuitText,
                                  kReplayRepeatText, kBestScoreTimeText})
        LocalizeText(El(scene, offset), text);
}

// 0x825A8AF0. 0 lets the log go, 1 "go", 2 "ready" with the round, 3 and 7 to 9 bring the log in, 4 and 5 the
// results (4 with the leaderboard, saving the game first), 6 the multiplayer finish, 10 the replay album.
void ChallengeCountdown_c_SetState(ChallengeCountdown* scene, int32_t state)
{
    constexpr float kResultsDelay = 2.0f; // flt_820FF0B0
    auto text = std::make_unique<char16_t[]>(kTextSize);
    text[0] = 0;
    Profile* const player = ScenePlayer(scene);
    scene->state = state;
    switch (state)
    {
    case 0:
        UsesStr_ready_helper(scene);
        if (!scene->logIsLeaving)
        {
            ChallengeCountdown_c_PlayLogTransitionAnim(scene, &scene->logDisappearAnim);
            scene->logIsLeaving = 1;
        }
        break;
    case 1:
        GameText_GetChallenge("go", text.get(), kTextSize, 1);
        Common_util_82A25780(El(scene, kMainText), text.get());
        Common_util_82A25780(El(scene, kChallengeName), u"");
        Show(scene, kChallengeName, false);
        Show(scene, kSeparator, false);
        break;
    case 2:
    {
        WorldLevel* const level = g_uiWorld->level;
        WorldHook4_util_823E7E90(level, g_uiWorld, 4);
        GameText_GetChallenge("ready", text.get(), kTextSize, 1);
        Common_util_82A25780(El(scene, kMainText), text.get());
        if (!level->hasRounds)
            break;
        const int32_t round = level->shownRound;
        const int32_t rounds = level->roundCount;
        GameText_GetChallenge("round", text.get(), kTextSize, 0);
        auto line = std::make_unique<char16_t[]>(kTextSize);
        line[0] = 0;
        WString_Printf(line.get(), kTextSize, text.get(), round, rounds);
        Common_util_82A25780(El(scene, kChallengeName), line.get());
        Show(scene, kChallengeName, true);
        Show(scene, kSeparator, true);
        break;
    }
    case 4:
        scene->awardsAreRunning = 1;
        scene->uploadStep = 1;
        scene->replaySaveState = 0;
        scene->unk194 = 3;
        scene->attachWasAnswered = 0;
        scene->resultsDelay = kResultsDelay;
        scene->stepTimer = kResultsSeconds;
        ChallengeCountdown_c_SetWinScreenState(scene, 0);
        if (g_savesInFlight.load() <= 0 && g_session.hasFirstPlayer && player == g_session.players[0] && !player->isGuest &&
            player->canSave && !player->isSignedOut)
            Player_SaveGame(player);
        ChallengeCountdown_c_PlayLogTransitionAnim(scene, &scene->logAppearAnim);
        scene->logIsEntering = 1;
        break;
    case 5:
        scene->awardsAreRunning = 1;
        scene->unk194 = 3;
        scene->replaySaveState = 0;
        scene->resultsDelay = kResultsDelay;
        Class82159308_util_825AA5B0(scene, false, true);
        scene->stepTimer = kResultsSeconds;
        scene->uploadStep = 0;
        ChallengeCountdown_c_SetWinScreenState(scene, 0);
        ChallengeCountdown_c_PlayLogTransitionAnim(scene, &scene->logAppearAnim);
        scene->logIsEntering = 1;
        break;
    case 6:
        scene->stepTimer = kResultsSeconds;
        GameText_GetChallenge("mpfin", text.get(), kTextSize, 1);
        Common_util_82A25780(El(scene, kMainText), text.get());
        ChallengeCountdown_c_PlayLogTransitionAnim(scene, &scene->logAppearAnim);
        scene->logIsEntering = 1;
        break;
    case 3:
    case 7:
    case 8:
    case 9:
        ChallengeCountdown_c_PlayLogTransitionAnim(scene, &scene->logAppearAnim);
        scene->logIsEntering = 1;
        break;
    case kStateAlbum:
    {
        struct AlbumSceneParams
        {
            void (*unk00)(void* data);
            void* unk04;
            int32_t picksEntry;   // 0x08, set, it picks an entry
            int32_t* pickedEntry; // 0x0C, where it puts it
        };
        scene->pickedAlbumEntry = -1;
        const AlbumSceneParams params{UsesStr_ready_callback, scene, 1, &scene->pickedAlbumEntry};
        scene->albumScene = App_OpenScene(g_app, kReplayAlbumScene, &params, static_cast<uint32_t>(player->padIndex),
                                      0, 0, 0, 0, 0);
        break;
    }
    default:
        break;
    }
}

// 0x825A8E88. Yes to attaching the blueprint.
bool UsesStr_leaderboard_upload_replay_callback_825A8E88(void* scene, Profile*)
{
    auto* const countdown = static_cast<ChallengeCountdown*>(scene);
    countdown->attachesBlueprint = 1;
    countdown->attachWasAnswered = 1;
    return true;
}

// 0x825A8EA0. No to attaching it.
bool UsesStr_leaderboard_upload_replay_callback_825A8EA0(void* scene, Profile*)
{
    auto* const countdown = static_cast<ChallengeCountdown*>(scene);
    countdown->attachesBlueprint = 0;
    countdown->attachWasAnswered = 1;
    return true;
}

// 0x825A8EC0. "leaderboard_upload_replay", with the transfer's percentage under it while it runs.
void Leaderboard_FormatUploadReplayText(void*, std::u16string* text)
{
    char16_t line[kUploadTextSize + 4] = {};
    LeaderboardUpload* const upload = Common_util_821BCFB8();
    const uint32_t percent = upload->transfer ? static_cast<uint32_t>(Group826C60D8(upload->transfer)) : 100u;
    GameText_GetIngame("leaderboard_upload_replay", line, kUploadTextSize, 1);
    text->assign(line);
    if (percent >= 100)
        return;
    WString_Printf(line, kUploadTextSize + 4, u"\n%d%%", percent);
    text->append(line);
}

// 0x825A8F90. The upload's steps: 1 asks the stats party for a match, 2 reads the board around the new rating,
// 3 offers the blueprint, 4 waits for the answer, 5 writes the score and sends the replay, then reports.
void ChallengeCountdown_c_UpdateLeaderboardUpload(ChallengeCountdown* scene)
{
    Profile* const player = ScenePlayer(scene);
    WorldLevel* const level = g_uiWorld->level;
    char16_t text[kUploadTextSize] = {};
    const auto fail = [&] {
        scene->uploadStep = 0;
        LeaderboardUpload* const upload = Common_util_821BCFB8();
        upload->wantsMatch = 0;
        upload->matchRequested = 0;
        GameText_GetFrontEnd("replays_leaderboarduploadfailed", text, kUploadTextSize, 1);
        Common_util_8255A9D8(player, text, "leaderboard_upload_completeok", nullptr, nullptr, 0, nullptr, nullptr);
    };
    const auto online = [&] { return player && player->multiplayerPrivilege && !player->isSignedOut && !player->isGuest; };
    // The time the board takes in milliseconds: what's left of the limit when the record has one.
    const auto boardTime = [&](const ChallengePlayerScores& value) {
        const ChallengeGameRecord* const record = FindType1(level->gameRecords);
        const float t = record->timeLimit > 0.0f ? record->timeLimit - value.time : value.time;
        return static_cast<int64_t>(t * 1000.0f);
    };

    switch (scene->uploadStep)
    {
    case 1:
        if (online())
        {
            LeaderboardUpload* const upload = Common_util_821BCFB8();
            upload->wantsMatch = 1;
            upload->scoreDropped = 0;
            scene->uploadStep = 2;
            GameText_GetIngame("leaderboard_upload_results", text, kUploadTextSize, 1);
            IngameView_ShowMsgBoxText(player, text, nullptr);
            return;
        }
        scene->uploadStep = 0;
        return;
    case 2:
    {
        constexpr uint32_t kInvertedScoreBase = 10000000;
        constexpr uint32_t kReadRows = 10;
        if (Common_util_821BCFB8()->scoreDropped)
        {
            fail();
            return;
        }
        if (g_statsParty->state != 5)
            return;
        if (!online())
        {
            fail();
            return;
        }
        const ChallengeGameRecord* const record = FindType1(level->gameRecords);
        const int32_t byScore = record->rankMode;
        const int32_t lowerFirst = record->lowerIsBetter;
        const uint64_t place = static_cast<uint64_t>(4 - level->playerScores[Session_LookupPlayerValue(player)].medal);
        uint32_t score = byScore == 1 ? static_cast<uint32_t>(level->playerScores[Session_LookupPlayerValue(player)].score)
                                      : 0u;
        const auto ms = static_cast<uint32_t>(boardTime(level->playerScores[Session_LookupPlayerValue(player)]));
        const int32_t view = ChallengeId_Order(static_cast<uint32_t>(record->challengeId));
        if (lowerFirst == 1)
            score = kInvertedScoreBase - score;
        const uint64_t xuid = player->xuid;
        LeaderboardUpload* const upload = Common_util_821BCFB8();
        upload->ownRowXuid = xuid;
        upload->readVerdict = 0;
        upload->expectedRating = ((static_cast<uint64_t>(score) << 32) | static_cast<uint32_t>(0u - ms)) | (place << 60);
        Class8214D060_util_824E60C0(Common_util_8226C0B8(), static_cast<uint32_t>(view), kReadRows, 1,
                                    UsesStr_leaderboard_upload_replay_callback);
        scene->uploadStep = 3;
        return;
    }
    case 3:
    {
        LeaderboardUpload* const upload = Common_util_821BCFB8();
        const uint32_t read = upload->readVerdict;
        if (read == 3)
        {
            scene->uploadsReplay = 0;
            fail();
            return;
        }
        if (read != 1 && read != 2)
            return;
        if (read != 1)
        {
            scene->uploadsReplay = 0;
            scene->uploadStep = 5;
            return;
        }
        scene->uploadsReplay = 1;
        const uint32_t index = Session_LookupPlayerValue(player);
        Entity* const entity = level->playerEntities ? level->playerEntities[index] : nullptr;
        if (FindType1(level->gameRecords)->usesPlayersVehicle && entity && entity->fallbackBlueprintId)
        {
            GameText_GetIngame("leaderboard_attach_blueprint", text, kUploadTextSize, 1);
            IngameView_ShowMsgBoxTwoButtons(player, text, "leaderboard_attach_ok",
                                            UsesStr_leaderboard_upload_replay_callback_825A8E88, scene,
                                            "leaderboard_attach_cancel",
                                            UsesStr_leaderboard_upload_replay_callback_825A8EA0, scene);
            scene->uploadStep = 4;
            return;
        }
        scene->uploadStep = 5;
        return;
    }
    case 4:
        if (player && !player->multiplayerPrivilege)
        {
            GameText_GetFrontEnd("replays_leaderboarduploadfailed", text, kUploadTextSize, 1);
            Common_util_8255A9D8(player, text, "leaderboard_upload_completeok", nullptr, nullptr, 0, nullptr,
                                 nullptr);
            LeaderboardUpload* const upload = Common_util_821BCFB8();
            upload->wantsMatch = 0;
            upload->matchRequested = 0;
            scene->uploadStep = 0;
            return;
        }
        if (scene->attachWasAnswered)
            scene->uploadStep = 5;
        return;
    case 5:
        break;
    default:
        return;
    }

    if (!scene->uploadStarted)
    {
        if (player && player->multiplayerPrivilege)
        {
            GameText_GetIngame(scene->uploadsReplay ? "leaderboard_upload_replay" : "leaderboard_upload_results", text,
                               kUploadTextSize, 1);
            IngameView_ShowMsgBoxText(player, text, scene->uploadsReplay ? Leaderboard_FormatUploadReplayText : nullptr);
            char16_t title[kTitleSize] = {};
            const ChallengeGameRecord* const record = FindType1(level->gameRecords);
            const int32_t byScore = record->rankMode;
            const int32_t lowerFirst = record->lowerIsBetter;
            const int32_t place = level->playerScores[Session_LookupPlayerValue(player)].medal;
            const int32_t score = byScore == 1 ? level->playerScores[Session_LookupPlayerValue(player)].score : 0;
            const ChallengePlayerScores& value = level->playerScores[Session_LookupPlayerValue(player)];
            const int64_t ms = boardTime(value);
            const int32_t view = ChallengeId_Order(static_cast<uint32_t>(record->challengeId));
            Challenge_FormatReplayTitle(title);
            void* buffer = nullptr;
            uint32_t size = 0;
            if (scene->uploadsReplay)
            {
                const float result = byScore == 1 ? static_cast<float>(score) : value.time;
                LevelScript* const script = Level_CurrentScript();
                scene->uploadsReplay = UsesStr_Head_Of_Server_8252B628(script->replaySave, script->world, title, place,
                                                                 &level->gameId, result, &buffer, &size)
                                    ? 1
                                    : 0;
                if (scene->uploadsReplay)
                {
                    scene->blueprint = nullptr;
                    scene->replay = buffer;
                    scene->replaySize = size;
                    const uint32_t index = Session_LookupPlayerValue(player);
                    Entity* const entity = level->playerEntities ? level->playerEntities[index] : nullptr;
                    if (FindType1(level->gameRecords)->usesPlayersVehicle && scene->attachesBlueprint && entity && entity->fallbackBlueprintId)
                    {
                        AssetId* const blueprint = &entity->fallbackBlueprintId;
                        void* const asset = *blueprint > kLastSlotBlueprint
                                                ? Asset_Get(blueprint, 0)
                                                : Storage_LoadAssetSync(blueprint, player, 0, 0, 0);
                        scene->blueprint = asset;
                        scene->blueprintSize = Asset_GetSize(asset);
                    }
                }
            }
            const int32_t total = scene->uploadsReplay ? static_cast<int32_t>(scene->blueprintSize + scene->replaySize + 12) : 0;
            LeaderboardUpload* const upload = Common_util_821BCFB8();
            upload->playerCreated = 0;
            upload->hasPendingScore = 0;
            upload->leaderboardView = 0;
            upload->score = 0;
            upload->invertsScore = 0;
            upload->timeMs = 0;
            upload->invertedRating = 0;
            upload->xuid = 0;
            upload->replaySize = 0;
            upload->writesReplaySize = 0;
            upload->matchRequested = 0;
            upload->hasPendingScore = 1;
            upload->leaderboardView = static_cast<uint32_t>(view);
            upload->score = static_cast<uint32_t>(score);
            upload->invertsScore = lowerFirst == 1 ? 1 : 0;
            upload->timeMs = static_cast<uint32_t>(ms);
            upload->invertedRating = static_cast<uint32_t>(4 - place);
            upload->xuid = g_session.players[0]->xuid;
            upload->replaySize = total;
            upload->writesReplaySize = scene->uploadsReplay;
        }
        else
        {
            if (scene->uploadsReplay)
            {
                GameText_GetFrontEnd("replays_leaderboarduploadfailed", text, kUploadTextSize, 1);
                Common_util_8255A9D8(player, text, "leaderboard_upload_completeok", nullptr, nullptr, 0, nullptr,
                                     nullptr);
            }
            scene->uploadsReplay = 0;
        }
        scene->uploadStarted = 1;
        return;
    }

    LeaderboardUpload* const upload = Common_util_821BCFB8();
    bool busy = upload->hasPendingScore != 0;
    if (upload->statsWrite && upload->statsWrite->state == 1)
        busy = true;
    if (upload->transfer && upload->transfer->state == 1)
        busy = true;
    if (g_statsParty->state)
        busy = true;
    if (busy)
        return;
    if (scene->uploadsReplay)
    {
        const int32_t view = ChallengeId_Order(static_cast<uint32_t>(FindType1(level->gameRecords)->challengeId));
        UsesStr_leaderboard_upload_replay_helper(Common_util_821BCFB8(), scene->replay, scene->replaySize,
                                                 static_cast<uint32_t>(view), scene->blueprint, scene->blueprintSize);
        scene->replayWasSent = 1;
        Mem_Free(scene->replay);
        scene->replay = nullptr;
        scene->replaySize = 0;
        if (scene->blueprint)
        {
            Asset_Release(scene->blueprint);
            scene->blueprint = nullptr;
            scene->blueprintSize = 0;
        }
        scene->uploadsReplay = 0;
        return;
    }
    if (scene->replayWasSent)
    {
        if (Common_util_821BCFB8()->transferFailed)
            GameText_GetFrontEnd("replays_leaderboarduploadfailed", text, kUploadTextSize, 1);
        else
            GameText_GetIngame("leaderboard_upload_complete", text, kUploadTextSize, 1);
        Common_util_8255A9D8(player, text, "leaderboard_upload_completeok", nullptr, nullptr, 0, nullptr, nullptr);
    }
    else
    {
        Class8215E940_util(player, 0);
    }
    scene->uploadStep = 0;
}

// 0x825A9A78
void UsesStr_ready_helper(ChallengeCountdown* scene)
{
    for (const uint32_t offset :
         {kStyleName, kWorldName, kScreenTitleText, kChallengeName, kContinueText, kContinueIcon, kSeparator,
          kScoreTimeTitle, kScoreTimeText, kBestScoreTimeTitle, kBestScoreTimeText, kNotesIcon, kJiggyIcon, kTTIcon,
          kNotesIconLabel, kJiggyIconLabel, kTTIconLabel, kToggleResultsIcon, kToggleResultsText, kSaveReplayIcon,
          kSaveReplayText, kViewReplayIcon, kViewReplayText, kDeviceSelectIcon, kDeviceSelectText})
        Show(scene, offset, false);
    for (uint32_t i = 0; i < 3; ++i)
    {
        Show(scene, kRatingIcons + 4 * i, false);
        Show(scene, kBestRatingIcons + 4 * i, false);
    }
}

// 0x825A9C00. The results' steps, each after its delay: the result, the best (skipping the awards unless it's beaten),
// then the notes, jiggy and time trophy awards the rating earns, each waiting for its dialog and the notes display.
void UsesStr_first_tt_award(ChallengeCountdown* scene, float dt)
{
    static constexpr float kStepDelays[kLastAwardStep + 1] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f, 0.5f,
                                                              0.0f, 0.0f, 0.5f, 0.0f, 0.5f, 0.0f, 0.5f, 1.0f};
    Profile* const player = ScenePlayer(scene);
    if (!scene->awardStep && !XuiElementIsShown(El(scene, kScreenTitleText)))
        return;
    scene->awardStepDelay -= dt;
    if (scene->awardStepDelay > 0.0f)
        return;
    RingQueueHolder* const queue = g_uiWorld->level->dialogQueue;
    WorldLevel* const level = g_uiWorld->level;
    do
    {
        const int32_t step = scene->awardStep;
        if (step == kLastAwardStep)
            break;
        switch (step)
        {
        case 1:
            Show(scene, kScoreTimeTitle, true);
            Show(scene, kScoreTimeText, true);
            for (uint32_t i = 0; i < 3; ++i)
                Show(scene, kRatingIcons + 4 * i, true);
            break;
        case 2:
        {
            Show(scene, kBestScoreTimeTitle, true);
            Show(scene, kBestScoreTimeText, true);
            for (uint32_t i = 0; i < 3; ++i)
                Show(scene, kBestRatingIcons + 4 * i, true);
            bool beaten = true;
            if (scene->notesFlag && HasFlag(player, scene->notesFlag))
            {
                if (scene->resultIsScore)
                {
                    const auto value = static_cast<uint32_t>(static_cast<int64_t>(scene->result));
                    const auto best = static_cast<uint32_t>(scene->bestResult);
                    beaten = scene->lowerIsBetter == 1 ? value < best : best < value;
                }
                else
                {
                    const float best = static_cast<float>(static_cast<uint32_t>(scene->bestResult)) * kAwardTimeScale;
                    beaten = scene->lowerIsBetter == 1 ? scene->result < best : scene->result > best;
                }
            }
            if (!beaten || scene->state == 5)
                scene->awardStep = 4;
            break;
        }
        case 3:
        {
            char16_t text[kTextSize];
            FormatResult(text, scene->resultIsScore != 0, scene->result, scene->timeLimit);
            Common_util_82A25780(El(scene, kBestScoreTimeText), text);
            if (g_uiWorld)
                WorldHook4_util_823E7E90(level, g_uiWorld, 8);
            if (scene->bestRating != scene->rating)
            {
                const int32_t shown = 3 - std::max(scene->rating, 1);
                for (int32_t i = 0; i < 3; ++i)
                {
                    void* const icon = El(scene, kBestRatingIcons + 4 * static_cast<uint32_t>(i));
                    if (shown == i)
                        XuiElementSetBounds(icon, scene->ratingIconWidth, scene->ratingIconHeight);
                    else
                        XuiElementSetBounds(icon, 0.0f, 0.0f);
                }
            }
            break;
        }
        case 4:
            for (const uint32_t offset : {kNotesIcon, kJiggyIcon, kTTIcon, kNotesIconLabel, kJiggyIconLabel,
                                          kTTIconLabel})
                Show(scene, offset, true);
            if (scene->state == 5 || scene->rating > 3)
                scene->awardStep = 15;
            else if (scene->notesFlag && HasFlag(player, scene->notesFlag))
                scene->awardStep = 7;
            break;
        case 5:
            Opaque(scene, kNotesIcon);
            if (!scene->skipsAwardWaits && g_uiWorld)
                WorldHook4_util_823E7E90(level, g_uiWorld, 5);
            if (!HasFlag(player, kFlagFirstNotes))
            {
                QueueAwardDialog(queue, scene, player, "first_notes_award");
                Player_SetFlag(player, 0, kFlagFirstNotes, true);
            }
            if (scene->notesFlag)
                Player_SetFlag(player, 0, scene->notesFlag, true);
            Player_AddNotes(player, scene->rewardCount * 10, 0, scene->skipsAwardWaits);
            break;
        case 6:
        case 9:
            if (AwardBusy(queue, scene, player))
                return;
            break;
        case 7:
            if (scene->rating > 2)
                scene->awardStep = 15;
            if (scene->jiggyFlag && HasFlag(player, scene->jiggyFlag))
                scene->awardStep = 10;
            break;
        case 8:
        {
            Opaque(scene, kJiggyIcon);
            if (!scene->skipsAwardWaits && g_uiWorld)
                WorldHook4_util_823E7E90(level, g_uiWorld, 6);
            const uint32_t flag = scene->jiggyFlag;
            Profile* const owner = scene->player;
            Player_SetFlag(owner, 0, flag, true);
            if (flag == kFlagLastJiggy)
                Player_AwardAchievement(owner, kAchievementLastJiggy);
            if (scene->rewardCount && scene->gameCounter)
                ScriptCommand_util_824AC1C0(owner, scene->gameCounter, scene->rewardCount, scene->skipsAwardWaits);
            if (!HasFlag(player, kFlagFirstJiggy))
            {
                QueueAwardDialog(queue, scene, player, "first_jiggy_award");
                Player_SetFlag(player, 0, kFlagFirstJiggy, true);
            }
            break;
        }
        case 10:
            if (scene->rating > 1)
                scene->awardStep = 15;
            if (scene->timeTrophyFlag && HasFlag(player, scene->timeTrophyFlag))
                scene->awardStep = 15;
            break;
        case 11:
        {
            Opaque(scene, kTTIcon);
            if (!scene->skipsAwardWaits && g_uiWorld)
                WorldHook4_util_823E7E90(level, g_uiWorld, 7);
            const int32_t count = Movie_SameAsset(&g_dlcTestTrackLevelId, g_uiWorld) ? 0 : scene->rewardCount;
            scene->timeTrophiesAwarded = UsesStr_first_tt_award_helper(player, scene->timeTrophyFlag, count, scene->skipsAwardWaits);
            if (!HasFlag(player, kFlagFirstTimeTrophy))
            {
                QueueAwardDialog(queue, scene, player, "first_tt_award");
                Player_SetFlag(player, 0, kFlagFirstTimeTrophy, true);
            }
            break;
        }
        case 12:
            if (AwardBusy(queue, scene, player))
                return;
            if (!scene->timeTrophiesAwarded)
                scene->awardStep = 15;
            break;
        case 13:
            ScriptCommand_util_824AC1C0(player, kCounterTimeTrophies, scene->timeTrophiesAwarded, scene->skipsAwardWaits);
            break;
        case 14:
            if (IngameView_GetNotesDisplayScene(g_app->layoutStack, player))
                return;
            break;
        case 15:
        {
            scene->awardsAreRunning = 0;
            Show(scene, kContinueIcon, true);
            Show(scene, kContinueText, true);
            const bool toggle = CanToggleResults(scene, player);
            Show(scene, kToggleResultsIcon, toggle);
            Show(scene, kToggleResultsText, toggle);
            Class82159308_util_825AA5B0(scene, CanSaveReplay(player), true);
            break;
        }
        default:
            break;
        }
        if (scene->awardStep == step)
            ++scene->awardStep;
        scene->awardStepDelay = scene->skipsAwardWaits || scene->state == 5 ? 0.0f : kStepDelays[scene->awardStep];
    } while (scene->awardStepDelay <= 0.0f);
}

// 0x825AA5B0
void Class82159308_util_825AA5B0(ChallengeCountdown* scene, bool enable, bool remember)
{
    if (remember)
        scene->couldSaveReplay = enable ? 1 : 0;
    Enable(scene, kSaveReplayButton, enable);
    Show(scene, kSaveReplayIcon, enable);
    Show(scene, kSaveReplayText, enable);
    Opaque(scene, kSaveReplayIcon);
    Opaque(scene, kSaveReplayText);
    Enable(scene, kDeviceSelectButton, enable);
    Show(scene, kDeviceSelectIcon, enable);
    Show(scene, kDeviceSelectText, enable);
    Opaque(scene, kDeviceSelectIcon);
    Opaque(scene, kDeviceSelectText);
    Enable(scene, kViewReplayButton, false);
    Show(scene, kViewReplayIcon, false);
    Show(scene, kViewReplayText, false);
}

// 0x825AA6A8
void Class82159308_vf6_helper_825AA6A8(ChallengeCountdown* scene, bool show)
{
    Show(scene, kScoreTimeTitle, show);
    Show(scene, kScoreTimeText, show);
    Show(scene, kBestScoreTimeTitle, show);
    Show(scene, kBestScoreTimeText, show);
    for (uint32_t i = 0; i < 3; ++i)
    {
        Show(scene, kRatingIcons + 4 * i, show);
        Show(scene, kBestRatingIcons + 4 * i, show);
    }
    for (const uint32_t offset : {kNotesIcon, kJiggyIcon, kTTIcon, kNotesIconLabel, kJiggyIconLabel, kTTIconLabel})
        Show(scene, offset, show);
}

// 0x825AA760
void Class82159308_shared(ChallengeCountdown* scene, bool show)
{
    constexpr uint32_t kPairs[][2] = {
        {kReplayQuitIcon, kReplayQuitText}, {kReplayRepeatIcon, kReplayRepeatText}, {kReplayBackIcon, kReplayBackText}};
    for (const auto& pair : kPairs)
    {
        Show(scene, pair[0], show);
        Show(scene, pair[1], show);
        Opaque(scene, pair[0]);
        Opaque(scene, pair[1]);
    }
}

// 0x825AA830. 0 shows the player's results, 1 to 3 the leaderboard's top, friends and own rows.
void ChallengeCountdown_c_SetWinScreenState(ChallengeCountdown* scene, uint32_t state)
{
    if (!scene->resultsPage)
    {
        Class82159308_vf6_helper_825AA6A8(scene, false);
    }
    else if (scene->resultsPage < 4)
    {
        Show(scene, kLeaderboard, false);
        XuiElementSetShow(scene->leaderboardErrorText, 0);
    }
    scene->resultsPage = state;
    char16_t text[kTextSize];
    text[0] = 0;
    char key[32];
    String_Printf(key, sizeof(key), "%s%d", "winscreenstate", state);
    GameText_GetIngame(key, text, kTextSize, 1);
    Common_util_82A25780(El(scene, kScreenTitleText), text);

    if (state >= 1 && state <= 3)
    {
        static constexpr uint32_t kReads[] = {0, 0, 2, 1}; // the top, the friends, around the player
        GameText_GetButtonMenu("mpfrontend_gamercard", text, kTextSize, 1);
        Common_util_82A25780(El(scene, kContinueText), text);
        Show(scene, kContinueText, false);
        Show(scene, kContinueIcon, false);
        Show(scene, kToggleResultsText, false);
        Show(scene, kToggleResultsIcon, false);
        scene->leaderboardIsShown = 1;
        scene->resultsShowLeaderboard = 1;
        Show(scene, kLeaderboard, true);
        XuiElementSetShow(scene->leaderboardErrorText, 1);
        j_XuiElementSetUserFocus(El(scene, kLeaderboard), kSharedSceneSlot);
        Leaderboard* const board = scene->leaderboard;
        board->readMode = kReads[state];
        Leaderboard_SelectBoard(board, board->world, board->act, board->challenge, true);
        if (board->filterText)
            XuiElementSetShow(board->filterText, 0);
        GameText_GetButtonMenu("cancel", text, kTextSize, 1);
        Common_util_82A25780(El(scene, kBackButtonText), text);
        Show(scene, kBackButtonText, true);
        Show(scene, kBackButtonIcon, true);
    }
    else if (!state && !scene->awardsAreRunning)
    {
        GameText_GetButtonMenu("continue", text, kTextSize, 1);
        Common_util_82A25780(El(scene, kContinueText), text);
        Show(scene, kScoreTimeTitle, true);
        Show(scene, kScoreTimeText, true);
        Show(scene, kBestScoreTimeTitle, true);
        Show(scene, kBestScoreTimeText, true);
        for (uint32_t i = 0; i < 3; ++i)
        {
            Show(scene, kRatingIcons + 4 * i, true);
            Show(scene, kBestRatingIcons + 4 * i, true);
        }
        scene->resultsShowLeaderboard = 0;
        for (const uint32_t offset :
             {kNotesIcon, kJiggyIcon, kTTIcon, kNotesIconLabel, kJiggyIconLabel, kTTIconLabel, kContinueText,
              kContinueIcon})
            Show(scene, offset, true);
        const bool toggle = CanToggleResults(scene, ScenePlayer(scene));
        Show(scene, kToggleResultsIcon, toggle);
        Show(scene, kToggleResultsText, toggle);
        j_XuiElementSetUserFocus(El(scene, kContinueButton), kSharedSceneSlot);
        scene->leaderboardIsShown = 0;
        Show(scene, kBackButtonText, false);
        Show(scene, kBackButtonIcon, false);
    }
    Class82159308_util_825AA5B0(scene, !scene->resultsShowLeaderboard && scene->couldSaveReplay, false);
    if (scene->resultsPage == 1 || scene->resultsPage == 2 || scene->resultsPage == 3)
        Enable(scene, kSaveReplayButton, true);
}

// 0x825AADB0. Back from the replay album: saves into the entry it picked, the live recording through the album's
// save or the frontend's replay into the album directly; the Xbox hands that one entry 0, not the pick.
void UsesStr_ready_callback(void* data)
{
    auto* const scene = static_cast<ChallengeCountdown*>(data);
    ReplayAlbum* const album = ReplayAlbum_Get();
    Profile* const player = ScenePlayer(scene);
    scene->state = scene->stateBeforeAlbum;
    if (scene->pickedAlbumEntry > -1)
    {
        if (scene->state == 4 || scene->state == 5)
        {
            auto text = std::make_unique<char16_t[]>(kTextSize);
            text[0] = 0;
            GameText_GetIngame("saving_title", text.get(), kTextSize, 1);
            IngameView_ShowMsgBoxText(player, text.get(), nullptr);
            scene->replaySaveTime = Time_SinceStartup();
            Common_util_821E81A0(El(scene, kContinueIcon), 0.0f);
            Common_util_821E81A0(El(scene, kSaveReplayIcon), 0.0f);
            char16_t title[kTitleSize] = {};
            WorldLevel* const level = g_uiWorld->level;
            const float result = PlayerResult(level, level->playerScores[Session_LookupPlayerValue(player)]);
            Challenge_FormatReplayTitle(title);
            const uint32_t place = static_cast<uint32_t>(level->playerScores[Session_LookupPlayerValue(player)].medal);
            ReplayAlbum_SaveReplay(album, scene->pickedAlbumEntry, title, 1, &level->gameId, static_cast<int32_t>(result),
                                   place, ChallengeCountdown_c_OnReplaySaved, scene);
            scene->replaySaveState = 1;
        }
        else
        {
            const int32_t thumbnailSize = g_finishedGameThumbnailSize;
            XSystemTime now;
            GetLocalTime(&now);
            scene->replaySaveState = Class82159308_util_824A53C0(album, 0, g_finishedGameReplayName, &now,
                                                        thumbnailSize ? g_finishedGameThumbnail : nullptr,
                                                        static_cast<uint32_t>(thumbnailSize), g_finishedGameReplay,
                                                        static_cast<uint32_t>(g_finishedGameReplaySize))
                                ? 2
                                : 3;
        }
    }
    scene->pickedAlbumEntry = -1;
    scene->albumScene = kNoScene;
}

// 0x825AB020
void ChallengeCountdown_c_OnReplaySaved(bool succeeded, void* scene)
{
    static_cast<ChallengeCountdown*>(scene)->replaySaveState = succeeded ? 3 : 2;
    ReplayAlbum_FindSaved(ReplayAlbum_Get());
}

// 0x825AB060
void Challenge_FormatReplayTitle(char16_t* out)
{
    char16_t challenge[kTitleSize] = {};
    char16_t world[kTitleSize] = {};
    char16_t act[kTitleSize] = {};
    WorldLevel* const level = g_uiWorld->level;
    if (level->gameRecords)
        GameText_GetChallenge(FindType1(level->gameRecords)->nameKey, challenge, kTitleSize, 1);
    if (level->gameRecords)
        GameText_GetChallenge(FindType1(level->gameRecords)->worldNameKey, world, kTitleSize, 1);
    int32_t worldIndex = 0;
    int32_t actIndex = 0;
    int32_t challengeIndex = 0;
    if (Class82159308_util_824A2338(&level->gameId, &worldIndex, &actIndex, &challengeIndex))
    {
        char key[20] = {};
        String_Printf(key, sizeof(key), "act%d", actIndex + 1);
        GameText_GetChallenge(key, act, kTitleSize, 1);
        WString_Printf(out, kTitleSize, u"%ls %ls - %ls", world, act, challenge);
        return;
    }
    WString_Printf(out, kTitleSize, u"%ls - %ls", world, challenge);
}
