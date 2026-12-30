#include "game/replay_saving.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/frame_timer.h"
#include "core/memory.h"
#include "game/app.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_sight.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/mp_player_text.h"
#include "game/net_vehicle_fields.h"
#include "game/online_services.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/replay_download.h"
#include "game/vehicle_block.h"
#include "game/session.h"
#include "libraries/xui.h"

std::deque<EntityAvatarProjectileNetObj*> g_localProjectileNetObjs;
int32_t g_replaySavingScene = -1;    // 0x82D8D004
float g_replaySavingSceneTime;       // 0x82D8D008
int32_t g_replaySavingDone;          // 0x82D8D00C
int32_t g_replaySavingSucceeded = 1; // 0x82D8D010
float g_timeoutScale = 1.0f;         // 0x82D8930C
float g_lastProjectileTurnTime;      // 0x82E19AE4
float g_netObjSpan;                  // 0x82E19C20

namespace
{
constexpr int32_t kTextCapacity = 0x800;
constexpr float kTurnInterval = 1.0f / 15.0f; // flt_82109BE0
} // namespace

// 0x8226FDB0. std::for_each with the bounds as the functor; the Xbox's position keeps an unset w.
NetObjBounds ReplaySaving_Update_helper_8226FDB0(NetObjMap::iterator first, NetObjMap::iterator last,
                                                   NetObjBounds bounds)
{
    for (; first != last; ++first)
    {
        Vec4 position{};
        NetField_ReadPosition(&static_cast<AvatarNetFields*>(first->second->fields)->position, &position.x);
        if (bounds.isSet)
        {
            bounds.minimum = Vec4{std::min(bounds.minimum.x, position.x), std::min(bounds.minimum.y, position.y),
                                std::min(bounds.minimum.z, position.z), std::min(bounds.minimum.w, position.w)};
            bounds.maximum = Vec4{std::max(bounds.maximum.x, position.x), std::max(bounds.maximum.y, position.y),
                                std::max(bounds.maximum.z, position.z), std::max(bounds.maximum.w, position.w)};
        }
        else
        {
            bounds.isSet = true;
            bounds.maximum = position;
            bounds.minimum = position;
        }
    }
    return bounds;
}

namespace
{
constexpr int32_t kPlayerTextScene = 23;
constexpr int32_t kVoiceTalking = 0;
constexpr int32_t kVoiceQuiet = 1;
constexpr int32_t kVoiceMuted = 2;
constexpr int32_t kVoiceNone = 3;

MPPlayerText* PlayerTextScene(uint32_t id)
{
    return static_cast<MPPlayerText*>(App_FindSceneInstance(g_app->sceneTable, id));
}
} // namespace

// 0x8226CCE0. Opens a scene for each local player in the top entry's slots and closes it for an empty slot; gives
// a new scene the player's name and colour once, then shows it with the player's voice state.
void ReplaySaving_Update_helper_8226CCE0()
{
    constexpr uint32_t kSlots = 2;
    for (auto& [entity, value] : g_playerSights)
    {
        std::string name;
        uint32_t colour = 255;
        for (uint32_t slot = 0; slot < kSlots; ++slot)
        {
            App_50* const owner = g_app->layoutStack;
            const App_50_Entry* const top = App_50_Top(owner);
            if (slot >= (top ? top->viewportCount : 0))
                continue;
            uint32_t& scene = value.nameTagScenes[slot];
            if (Profile* const profile = Session_GetLocalPlayerInSlot(top->playerSlots[slot], false))
            {
                if (scene == kNoScene)
                {
                    const MPPlayerTextParams params{entity, Player_SlotFromController(profile), nullptr};
                    scene = App_OpenScene(g_app, kPlayerTextScene, &params,
                                          static_cast<uint32_t>(profile->padIndex), reinterpret_cast<uintptr_t>(entity),
                                          0, 0, 0, 0);
                }
            }
            else if (scene != kNoScene)
            {
                const uint32_t id = scene;
                MPPlayerText* const text = PlayerTextScene(id);
                text->params.entity = nullptr;
                text->params.replayEntity = nullptr;
                App_CloseScene(g_app, &id, 1);
                scene = kNoScene;
            }
        }

        int32_t state = kVoiceNone;
        MultiplayerObject* const net = entity->netObject;
        MultiplayerObject* const player = net ? net->player : nullptr;
        if (!player)
        {
            value.isSeen[0] = 0;
            value.isSeen[1] = 0;
        }
        else
        {
            if (player->party->mode == 3)
                state = kVoiceNone;
            else if (!NetObj_IsLocal(player) && Common_util_826939F0(player, nullptr))
                state = kVoiceMuted;
            else if (!static_cast<uint8_t>(PlayerFields(player)->hasHeadset()->vf14()))
                state = kVoiceNone;
            else
                state = Common_util_82693B60(player) ? kVoiceTalking : kVoiceQuiet;

            for (uint32_t slot = 0; slot < kSlots; ++slot)
            {
                if (value.hasName[slot] || value.nameTagScenes[slot] == kNoScene)
                    continue;
                name = Common_util_82693270(player);
                UIManager* const ui = UIManager_Get();
                if (!(g_isOnline && ui->isInLobby))
                {
                    uint32_t playerColour;
                    colour = *Common_util_824B2B48(&playerColour, player);
                }
                if (value.nameTagScenes[slot] != kNoScene)
                    ReplaySaving_util_825C94C8(PlayerTextScene(value.nameTagScenes[slot]), name.c_str(), colour);
                value.hasName[slot] = 1;
            }
        }

        for (uint32_t slot = 0; slot < kSlots; ++slot)
        {
            const uint32_t id = value.nameTagScenes[slot];
            if (id == kNoScene)
                continue;
            XuiElementSetShow(PlayerTextScene(id)->object, value.isSeen[slot]);
            MPPlayerText* const text = PlayerTextScene(id);
            if (text->voiceState == state)
                continue;
            text->voiceState = state;
            XuiElementSetShow(text->icon, 1);
            XuiElementSetShow(text->iconTalking, 0);
            XuiElementSetShow(text->iconQuiet, 0);
            XuiElementSetShow(text->iconMuted, 0);
            if (state == kVoiceNone)
                XuiElementSetShow(text->icon, 0);
            else if (state == kVoiceQuiet)
                XuiElementSetShow(text->iconQuiet, 1);
            else if (state != kVoiceTalking)
                XuiElementSetShow(text->iconMuted, 1);
            else
                XuiElementSetShow(text->iconTalking, 1);
        }
    }
}

// 0x821C7AC8. Closes a scene a second after it opened, clears the net frame values, turns g_localProjectileNetObjs
// every 1/15 s, measures the net objects' span and steps the online services.
void ReplaySaving_Update()
{
    if (g_replaySavingScene != -1 && Time_SinceStartup() - g_replaySavingSceneTime > 1.0f && g_replaySavingDone)
    {
        const uint32_t scene = static_cast<uint32_t>(g_replaySavingScene);
        App_CloseScene(g_app, &scene, 1);
        g_replaySavingScene = -1;
        if (!g_replaySavingSucceeded && g_session.hasFirstPlayer)
        {
            char16_t text[kTextCapacity] = {};
            GameText_GetIngame("saving_failed_title", text, kTextCapacity, 1);
            Common_util_8255A9D8(g_session.players[0], text, "replay_saving_done_button", 0, 0, 0, 0, 0);
        }
    }

    g_timeoutScale = 1.0f;
    g_networkSettings.unk94 = 0.1f;
    g_networkSettings.isDebugMode = 0;
    std::fill(std::begin(g_networkSettings.unk98), std::end(g_networkSettings.unk98), 0.0f);
    std::memset(g_networkSettings.unk16C, 0, sizeof(g_networkSettings.unk16C));
    ReplaySaving_Update_helper_8226CCE0();

    const float now = Time_SinceStartup();
    if (now - g_lastProjectileTurnTime > kTurnInterval && !g_localProjectileNetObjs.empty())
    {
        g_lastProjectileTurnTime = now;
        EntityAvatarProjectileNetObj* const front = g_localProjectileNetObjs.front();
        if (front)
        {
            g_localProjectileNetObjs.pop_front();
            g_localProjectileNetObjs.push_back(front);
            std::memset(front->peerUpdateDue, 1, sizeof(front->peerUpdateDue));
        }
    }

    const NetObjBounds bounds =
        ReplaySaving_Update_helper_8226FDB0(g_netObjects.begin(), g_netObjects.end(), NetObjBounds{});
    if (bounds.isSet)
    {
        const float dx = bounds.minimum.x - bounds.maximum.x;
        const float dy = bounds.minimum.y - bounds.maximum.y;
        const float dz = bounds.minimum.z - bounds.maximum.z;
        g_netObjSpan = std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    UsesStr_V_3i_OSInfo(OnlineServices_Get());
    ReplaySaving_Update_helper_82267A00(Common_util_821BCFB8());
    ReplaySaving_Update_helper(Common_util_8226C0B8());
    ReplayDownloader* const download = Network_util_824E6CC8();
    if (download->transfer)
    {
        ReplaySaving_shared_826C5E38(download->transfer);
        const int32_t state = download->transfer->state;
        if (state == 0)
        {
            download->bufferSize = download->transfer->transferredSize;
            Mem_Free(download->transfer);
            download->transfer = nullptr;
        }
        else if (state == 2)
        {
            if (download->buffer)
            {
                Mem_Free(download->buffer);
                download->buffer = nullptr;
                download->bufferSize = 0;
            }
            Mem_Free(download->transfer);
            download->transfer = nullptr;
        }
    }
    if (!download->transfer && download->requestedXuid)
        ReplaySaving_util_824E6B98(download);

    ReplayPlayerStreams* const list = Common_util_82261A88();
    for (PlayerRewind& entry : list->entries)
    {
        if (entry.isActive)
            ReplaySaving_Update_helper_824DB880(&entry);
    }
}

// 0x82261A88. Made on first use, each entry keeping up to 10 chunks; the Xbox frees their lists at exit.
ReplayPlayerStreams* Common_util_82261A88()
{
    static ReplayPlayerStreams* const list = [] {
        static ReplayPlayerStreams made;
        made.playbackCue = g_audioSettings->playbackCue;
        for (PlayerRewind& entry : made.entries)
        {
            entry.list = &made;
            entry.maxChunks = 10;
            banjoactor_util_824DC028(&entry);
        }
        return &made;
    }();
    return list;
}

// 0x824DC028
void banjoactor_util_824DC028(PlayerRewind* entry)
{
    if (entry->isPlaying)
        ReplaySaving_util_824DC340(entry);
    VehicleNetObj_util_824DB620(&entry->rideLink, nullptr);
    VehicleNetObj_util_824DB620(&entry->playerLink, nullptr);
    entry->isPlaying = 0;
    entry->isActive = 0;
    entry->chunks.clear();
    entry->framesPlayed = 0;
    entry->nextFlags = 0;
    entry->speed = 1;
    entry->playedFlags = 0;
}

namespace
{
constexpr uint32_t kRecordsPerChunk = 30;
} // namespace

// 0x824DC0C8
bool ReplaySaving_util_824DC0C8(MultiplayerObject* player, MultiplayerObject* ride)
{
    return player && player->linkedObject && NetObj_IsLocal(player) && ride && ride->linkedObject && NetObj_IsLocal(ride);
}

// 0x824DC870
uint32_t Common_util_824DC870(const PlayerRewind* entry)
{
    if (entry->chunks.empty())
        return 0;
    return kRecordsPerChunk * (static_cast<uint32_t>(entry->chunks.size()) - 1) + entry->chunks.back().recordCount;
}

// 0x824DC520. Takes the last record off, and its chunk with it once that empties.
RewindRecord ReplaySaving_Update_helper_824DC520(PlayerRewind* entry)
{
    RewindChunk& chunk = entry->chunks.back();
    const RewindRecord record = chunk.records[--chunk.recordCount];
    if (!chunk.recordCount)
        entry->chunks.pop_back();
    return record;
}

// 0x824DC5F8. Halfway between the two: the rotations slerped, the rest averaged. The Xbox leaves flags as the
// stack had it.
RewindRecord ReplaySaving_Update_helper_824DC5F8(const RewindRecord& a,
                                                            const RewindRecord& b)
{
    const auto mid = [](const Vec4& p, const Vec4& q) {
        return Vec4{(p.x + q.x) * 0.5f, (p.y + q.y) * 0.5f, (p.z + q.z) * 0.5f, (p.w + q.w) * 0.5f};
    };
    RewindRecord out;
    out.position = mid(a.position, b.position);
    out.rotation = Quat_Slerp(a.rotation, b.rotation, 0.5f);
    out.velocity = mid(a.velocity, b.velocity);
    out.turnRate = mid(a.turnRate, b.turnRate);
    out.cameraPosition = mid(a.cameraPosition, b.cameraPosition);
    out.cameraRotation = Quat_Slerp(a.cameraRotation, b.cameraRotation, 0.5f);
    return out;
}

// 0x824DC2A0. Hands the playback sound the speed as its rewind_speed slider: 0 up to normal, 1 at one and a half, 2
// at double.
void UsesStr_rewind_speed(PlayerRewind* entry)
{
    if (!entry->soundPlays)
        return;
    int32_t speed = 0;
    if (entry->speed == 2)
        speed = 1;
    else if (entry->speed == 3)
        speed = 2;
    AudioEmitter_SetSliderValue(entry->sound.emitter, "rewind_speed", static_cast<float>(speed));
    VehicleEngine_util(entry->sound.emitter, "rewind_speed");
}

// 0x824DC180. Starts playing back what the entry kept, at normal speed, when both its net objects are local; the ride's
// net object marks it and the entry's list's cue plays.
void WorldHook4_shared_helper_824DC180(PlayerRewind* entry)
{
    constexpr int32_t kPlaybackSoundSlot = 4;
    MultiplayerObject* const ride = entry->rideLink.Owner();
    if (!ride || !Common_util_824DC870(entry))
        return;
    if (!ReplaySaving_util_824DC0C8(entry->playerLink.Owner(), ride))
        return;
    NetField_SetBool(&VehicleFields(ride)->isRewinding, true);
    entry->isPlaying = 1;
    entry->speed = 1;
    entry->framesPlayed = 0;
    entry->playedFlags = 0;
    GameWorld* const world = reinterpret_cast<Entity*>(ride->linkedObject)->world;
    if (!world)
        return;
    entry->sound = {nullptr, 0xFFFFFFFFu, -1};
    Common_util_82261608(&world->audioWorkspace, &entry->sound, &entry->list->playbackCue, nullptr, kPlaybackSoundSlot, nullptr,
                         nullptr, 1.0f);
    entry->soundPlays = 1;
    UsesStr_rewind_speed(entry);
}

// 0x824DC340. Ends the playback: hands the last record's pose to the ride and clears the ride net object's flag.
void ReplaySaving_util_824DC340(PlayerRewind* entry)
{
    if (MultiplayerObject* const owner = entry->rideLink.Owner())
    {
        if (auto* const ride = reinterpret_cast<Entity*>(owner->linkedObject))
        {
            const RewindRecord& record = entry->lastPlayed;
            float angles[3];
            QuaternionToAngles(record.rotation, angles);
            ride->hasReplayPose = 1;
            ride->replayPosition = record.position;
            std::copy(std::begin(angles), std::end(angles), ride->replayAngles);
            ride->replayVelocity = record.velocity;
            ride->replayAngularVelocity = record.turnRate;
        }
        NetField_SetBool(&VehicleFields(owner)->isRewinding, false);
    }
    if (entry->soundPlays)
    {
        Common_util_8239F790(&entry->sound, true, 0);
        entry->soundPlays = 0;
    }
    entry->playedFlags = 0;
    entry->isPlaying = 0;
}

namespace
{
// Fires the ride's blocks that have the flag.
void FireBlocks(Entity* ride, uint32_t flag)
{
    for (Entity_1498* block = ride->blocks; block < ride->blocksEnd; ++block)
    {
        if (block->flags & flag)
            Common_util_8260FC20(block->block, ride, 0);
    }
}
} // namespace

// 0x824DB880. Records a frame of the ride and the player's camera, or while isPlaying is set plays the records back
// in reverse at the speed speed. The Xbox traps taking a record from none; the port ends the playback.
void ReplaySaving_Update_helper_824DB880(PlayerRewind* entry)
{
    MultiplayerObject* const playerNet = entry->playerLink.Owner();
    MultiplayerObject* const rideNet = entry->rideLink.Owner();
    if (!ReplaySaving_util_824DC0C8(playerNet, rideNet))
    {
        banjoactor_util_824DC028(entry);
        return;
    }
    auto* const ride = reinterpret_cast<Entity*>(rideNet->linkedObject);
    auto* const player = reinterpret_cast<Entity*>(playerNet->linkedObject);
    if (ride->health == 0.0f)
    {
        banjoactor_util_824DC028(entry);
        return;
    }

    if (!entry->isPlaying)
    {
        std::list<RewindChunk>& chunks = entry->chunks;
        if (chunks.empty())
        {
            chunks.emplace_back();
        }
        else if (chunks.back().recordCount >= kRecordsPerChunk)
        {
            chunks.emplace_back();
            if (chunks.size() > entry->maxChunks)
                chunks.pop_front();
        }
        RewindChunk& chunk = chunks.back();
        PlayerCamera* const view = player->camera;
        RewindRecord record;
        record.position = ride->position;
        record.rotation = ride->rotation;
        record.velocity = ride->velocity;
        record.turnRate = ride->angularVelocity;
        record.cameraPosition = view->camera.position;
        Common_util_82261F10(&view->camera, &record.cameraRotation);
        record.flags = entry->nextFlags;
        entry->nextFlags = 0;
        chunk.records[chunk.recordCount++] = record;
        return;
    }

    const uint32_t frame = ++entry->framesPlayed;
    uint32_t flags = 0;
    bool ended = false;
    float scale = 1.0f;
    switch (entry->speed)
    {
    case 0:
        scale = 0.5f;
        if (frame & 1)
        {
            if (entry->chunks.empty())
                ended = true;
            else
                entry->lastPlayed = entry->chunks.back().records[entry->chunks.back().recordCount - 1];
        }
        else if (Common_util_824DC870(entry) < 2)
        {
            ended = true;
        }
        else
        {
            entry->lastPlayed = ReplaySaving_Update_helper_824DC520(entry);
            const RewindRecord next = entry->chunks.back().records[entry->chunks.back().recordCount - 1];
            entry->lastPlayed = ReplaySaving_Update_helper_824DC5F8(entry->lastPlayed, next);
            flags = entry->lastPlayed.flags;
        }
        break;
    case 1:
        if (entry->chunks.empty())
        {
            ended = true;
            break;
        }
        entry->lastPlayed = ReplaySaving_Update_helper_824DC520(entry);
        flags = entry->lastPlayed.flags;
        break;
    case 2:
        scale = 1.5f;
        if (frame & 1)
        {
            if (entry->chunks.empty())
            {
                ended = true;
                break;
            }
            entry->lastPlayed = ReplaySaving_Update_helper_824DC520(entry);
            flags = entry->lastPlayed.flags;
        }
        else if (Common_util_824DC870(entry) < 2)
        {
            ended = true;
        }
        else
        {
            const RewindRecord a = ReplaySaving_Update_helper_824DC520(entry);
            const RewindRecord b = ReplaySaving_Update_helper_824DC520(entry);
            entry->lastPlayed = ReplaySaving_Update_helper_824DC5F8(a, b);
            flags = b.flags | a.flags;
        }
        break;
    case 3:
        scale = 2.0f;
        if (Common_util_824DC870(entry) < 2)
        {
            ended = true;
            break;
        }
        entry->lastPlayed = ReplaySaving_Update_helper_824DC520(entry);
        flags = entry->lastPlayed.flags | ReplaySaving_Update_helper_824DC520(entry).flags;
        break;
    default:
        break;
    }

    if (ended || !Common_util_824DC870(entry))
    {
        ReplaySaving_util_824DC340(entry);
        return;
    }
    const RewindRecord record = entry->lastPlayed;
    float angles[3];
    QuaternionToAngles(record.rotation, angles);
    const Vec4 velocity{-record.velocity.x * scale, -record.velocity.y * scale, -record.velocity.z * scale,
                        -record.velocity.w * scale};
    const Vec4 turn{-record.turnRate.x * scale, -record.turnRate.y * scale, -record.turnRate.z * scale,
                    -record.turnRate.w * scale};
    banjoactor_util_822B0B20(ride, &record.position, angles, &velocity, &turn, 1);
    Common_util_82217AC8(player);
    if (PlayerCamera* const view = player->camera)
    {
        view->forcesPosition = 1;
        view->forcesRotation = 1;
        view->forcedPosition = record.cameraPosition;
        view->forcedRotation = record.cameraRotation;
    }
    entry->playedFlags = flags;
    if (flags & 0x6)
        FireBlocks(ride, 0x400000);
    if (entry->playedFlags & 0x80)
        FireBlocks(ride, 0x8000000);
    if (entry->playedFlags & 0x18)
        FireBlocks(ride, 0x4000);
    if (entry->playedFlags & 0x60)
        FireBlocks(ride, 0x800000);
}

// 0x824DCA88
void vehicleBlockStickyBall_util_824DCA88(ReplayPlayerStreams* list, const Entity* vehicle, uint32_t flags)
{
    if (!g_isOnline)
        return;
    for (PlayerRewind& entry : list->entries)
    {
        if (!entry.isActive || entry.isPlaying)
            continue;
        const MultiplayerObject* const ride = entry.rideLink.Owner();
        if (ride && reinterpret_cast<const Entity*>(ride->linkedObject) == vehicle)
            entry.nextFlags |= flags;
    }
}

// 0x824DC9C0
void Group8221A350_824DC9C0(ReplayPlayerStreams* list, Entity* entity)
{
    const bool local = entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
    if (!local)
        return;
    for (PlayerRewind& entry : list->entries)
    {
        if (entry.isActive && entry.playerSlot == Player_SlotFromController(entity->player))
        {
            if (!entry.isPlaying)
                entry.nextFlags |= 1;
            return;
        }
    }
}
