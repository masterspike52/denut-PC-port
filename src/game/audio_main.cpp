#include "game/audio_main.h"

#include <cstring>

#include "core/memory.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/level_script.h"
#include "game/r1_audio.h"
#include "game/worlds.h"

AudioSystem_c* g_audioSystem;                     // 0x82DB7384
AudioWorkspaceManager_c* g_audioWorkspaceManager; // 0x82DB7388
AudioCategoryManager_c* g_audioCategoryManager;   // 0x82DB738C
float g_sfxVolume = 1.0f;                         // 0x82D9F948
float g_speechVolume = 1.0f;                      // 0x82D9F94C
float g_musicVolume = 1.0f;                       // 0x82D9F950

// 0x8226F7A8
void World_Update_helper_8226F7A8(uint32_t workspace)
{
    g_audioWorkspaceManager->vf13(workspace);
}

// 0x82259C28
void* AudioManager_Vf14(uint32_t workspace)
{
    return g_audioWorkspaceManager->vf14(workspace);
}

// 0x821B8AB0
void AudioManager_Vf15(uint32_t workspace)
{
    g_audioWorkspaceManager->vf15(workspace);
}

// 0x821B8A80
bool AudioSystem_Vf5()
{
    return g_audioSystem->Get32_54() != 0;
}

// 0x821B8A98
void AudioSystem_Vf4(float frameTime)
{
    g_audioSystem->Tick(frameTime);
}

// 0x821BA000
void Audio_Update_helper(uint32_t viewport, int32_t owner, uint32_t workspace)
{
    R1_Audio_AudioListenerManager_c_GetManager(workspace)->vf10(viewport, owner, 0, 0.0f);
}

// 0x821BA250
void Audio_Update_helper_821BA250(uint32_t viewport, uint32_t workspace)
{
    R1_Audio_AudioListenerManager_c_GetManager(workspace)->vf1(viewport);
}

// 0x822740A0
void Common_util_822740A0(const char* name, float value)
{
    g_audioSystem->GlobalVariableSetValue(name, value);
}

// 0x8239FA98. Sets the node's slider to the path's highest value over the viewports' listeners.
// The Xbox prints an error for a listener without a position; the port skips it silently.
void meTickPath(uint32_t* workspace, WorldAudioPath* node)
{
    if (!node->variableName || !*node->variableName)
        return;

    float value = 0.0f;
    for (int32_t listener = 0;; ++listener)
    {
        int32_t viewports = 0;
        for (Camera* camera : g_viewportCameras)
        {
            if (camera)
                ++viewports;
        }
        if (listener >= viewports)
            break;

        const float* position = j_R1_Audio_AudioListenerManager_c_GetManager(*workspace)->vf5(listener);
        if (!position)
            continue;
        const float pathValue = R1_Audio_AudioPathManager_c_GetManager(*workspace)->GetVariableValue(node->path,
                                                                                                    position);
        value = value - pathValue >= 0.0f ? value : pathValue;
    }

    if (node->emitter)
        AudioEmitter_SetSliderValue(node->emitter, node->variableName, value);
    else
        Common_util_822740A0(node->variableName, value);
}

// 0x8239F8E8. Makes the audio path (behaviour 2 with a slider name) and a node for it on the world's list, which
// keeps falling paths; the node goes on even when the path fails. The Xbox prints errors the port drops.
bool sceneSfxCreatePath(GameWorld* world, int32_t path, const char* name, bool loop)
{
    auto* const node = static_cast<WorldAudioPath*>(Mem_Alloc(sizeof(WorldAudioPath)));
    if (!node)
        return false;
    node->prev = nullptr;
    node->next = nullptr;
    node->path = path;
    node->emitter = nullptr;
    node->variableName = nullptr;
    if (name)
    {
        // One byte more than the copy needs, as on the Xbox.
        const size_t length = std::strlen(name);
        auto* const copy = static_cast<char*>(Mem_Alloc(static_cast<uint32_t>(length + 2)));
        std::memcpy(copy, name, length + 1);
        node->variableName = copy;
    }
    const bool made = j_R1_Audio_AudioPathManager_c_GetManager(world->audioWorkspace)
                          ->CreateAudioPath(path, loop ? 1 : 0, name ? 2 : 0, nullptr, 0, nullptr);

    WorldLink* after = &world->audioPaths;
    for (WorldLink* at = after->next; at; at = at->next)
    {
        after = at;
        if (path > static_cast<WorldAudioPath*>(at)->path)
        {
            after = at->prev;
            break;
        }
    }
    WorldLink* const next = after->next;
    after->next = node;
    node->prev = after;
    node->next = next;
    if (next)
        next->prev = node;
    return made;
}

// 0x82238ED0. Plays the cue on the world's audio path and keeps its handle in the path's node; the Xbox only prints
// an error when the path has no node.
void sceneSfxPlayOnPath(GameWorld* world, int32_t path, const uint32_t* cue)
{
    WorldAudioPath* node = nullptr;
    for (WorldLink* at = world->audioPaths.next; at; at = at->next)
    {
        if (static_cast<WorldAudioPath*>(at)->path == path)
        {
            node = static_cast<WorldAudioPath*>(at);
            break;
        }
    }
    if (!node)
        return;
    void* handle = R1_Audio_audioCuePrepareDispatcher_wrapper_82B48858(*cue, path, world->audioWorkspace);
    if (handle)
    {
        Common_util_821ED008(handle, 1.0f);
        handle = audioCuePlayPrepared(handle);
    }
    node->emitter = handle;
    Common_util_822617F0(nullptr, cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
}

// 0x82B48640
void Audio_CreateManagers(const AudioManagerConfig* config)
{
    g_audioSystem = R1_Audio_util_82222610();
    g_audioSystem->Init(config);
    g_audioWorkspaceManager = R1_Audio_util_82222D18();
    g_audioCategoryManager = R1_Audio_util_82272818();
}

// 0x82B486A0
void Music_Init_helper(void* data, const char* directory, AssetId id)
{
    g_audioSystem->vf2(static_cast<const AudioSystemData*>(data), directory, id);
}

// 0x82B488E8. The workspace the handle's sound is in, or 0xFFFFFFFF.
uint32_t Class82150178_util_82B488E8(void* handle)
{
    return g_audioSystem->vf17(handle);
}

// 0x82B48B80
int32_t Class82150178_vf13_helper_82B48B80(void* handle)
{
    return g_audioSystem->vf18(handle);
}

// 0x82299FA8
bool Class82150178_vf13_helper(void** handle)
{
    const int32_t cue = Class82150178_vf13_helper_82B48B80(*handle);
    if (cue == -1)
        return false;
    const uint32_t workspace = Class82150178_util_82B488E8(*handle);
    LevelScript_ReleaseHandle(*handle);
    Audio_StopCue(*handle, 0);
    *handle = R1_Audio_audioCuePlayDispatcher_wrapper(static_cast<uint32_t>(cue), workspace);
    return *handle != reinterpret_cast<void*>(static_cast<intptr_t>(-1));
}

// 0x82205A78. Moves the sound source of the handle's sound.
void entityAvatarBuggy_util_82205A78(void* handle, const float* position)
{
    const uint32_t workspace = g_audioSystem->vf17(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace != 0xFFFFFFFF && source != -1)
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->SetSoundSourcePosition(source, position);
}

// 0x8224ADE8. Turns the sound source of the handle's sound.
void Common_util_8224ADE8(void* handle, const float* direction)
{
    const uint32_t workspace = g_audioSystem->vf17(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace != 0xFFFFFFFF && source != -1)
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->SetSoundSourceDirection(source, direction);
}

// 0x82245920
bool Audio_CueExists(uint32_t cue)
{
    return R1_Audio_util_8222D170(g_audioSystem, cue) != nullptr;
}

// 0x82B48C80
bool ScriptCommand_util_helper_82B48C80(uint32_t cue, uint32_t cue2)
{
    return g_audioSystem->vf19(cue, cue2);
}

// 0x82B48A78
void Audio_StopCue(void* handle, int32_t immediate)
{
    const uint32_t workspace = g_audioSystem->vf17(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace != 0xFFFFFFFF && source != -1)
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->vf32(source, handle, immediate != 0);
}

// 0x822261A0. The cue's state, 0 when the handle has no workspace or source.
int32_t AudioEmitter_IsHandlePlaying(void* handle)
{
    const uint32_t workspace = g_audioSystem->vf17(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace == 0xFFFFFFFF || source == -1)
        return 0;
    return R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->vf51(source, handle);
}

// 0x82B48AF8. The handle's slider value, 0 when the handle has no workspace or source.
float Audio_GetSoundSliderValue(void* handle, const char* name)
{
    const uint32_t workspace = g_audioSystem->vf17(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace == 0xFFFFFFFF || source == -1)
        return 0.0f;
    return R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->GetSliderValue(source, handle, name);
}

// 0x82B48D48
bool Level_util_82B48D48()
{
    return R1_Audio_util_82274E60()->vf2();
}

// 0x82B48708
void Audio_PauseWorkspaceSounds(uint32_t workspace, bool pause)
{
    g_audioWorkspaceManager->PauseAllSounds(workspace, pause);
}

// 0x82B486C8
AudioWorkspace_c* SceneSfx_LoadBank(uint32_t workspace)
{
    return g_audioWorkspaceManager->CreateWorkspaceObject(workspace);
}

// 0x82B486E8
void Audio_DestroyWorkspace(uint32_t workspace)
{
    g_audioWorkspaceManager->DestroyWorkspace(workspace);
}

// 0x82B48748
void Audio_StopWorkspaceSounds(int32_t workspace, uint32_t immediate)
{
    g_audioWorkspaceManager->StopAllSounds(workspace, immediate);
}

// 0x82B48788
void World_OnLeaving_helper_82B48788(uint32_t workspace)
{
    g_audioWorkspaceManager->vf19(workspace);
}

// 0x82B487A8
void World_OnActivated_helper_82B487A8(uint32_t workspace)
{
    g_audioWorkspaceManager->vf20(workspace);
}

// 0x82B48D10. Every global variable back to its default.
void Level_Destroy_helper_82B48D10()
{
    R1_Audio_util_82222610()->vf32();
}

// 0x82B48988
void Audio_PauseSound(void* handle, bool pause)
{
    const uint32_t workspace = g_audioSystem->vf17(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace != 0xFFFFFFFF && source != -1)
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->PauseSound(source, handle, pause);
}

// 0x82B48A08
bool EntitySceneControlBanjoXKlungosArcade_util_82B48A08(void* handle)
{
    const uint32_t workspace = g_audioSystem->vf17(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace == 0xFFFFFFFF || source == -1)
        return false;
    return R1_Audio_AudioSoundSourceManager_c_IsSoundPaused(R1_Audio_AudioSoundSourceManager_c_GetManager(workspace),
                                                           source, handle);
}

// 0x82B48CB0
void Group82B48CB0(const char* category, float target, float duration)
{
    g_audioCategoryManager->vf0(category, target, duration);
}

// 0x82B48CD0. Returns the duck's id.
uint32_t R1_Audio_util_82B48CD0(const char* category, float target, float duration)
{
    return g_audioCategoryManager->vf1(category, target, duration);
}

// 0x82B48CF0
void R1_Audio_util_82B48CF0(uint32_t duck, float duration)
{
    g_audioCategoryManager->vf3(duck, duration);
}

// 0x82B48D98
void R1_Audio_AudioDSPManager_c_EnableCompressor_thunk(bool enable)
{
    R1_Audio_AudioDSPManager_c_EnableCompressor(g_audioSystem->masteringVoice, enable);
}

// 0x82B48DA8
void R1_Audio_AudioDSPManager_c_SetCompressor_thunk(float gain, float threshold, float ratio, float attack, float release,
                                                    float window)
{
    R1_Audio_AudioDSPManager_c_SetCompressor(g_audioSystem->masteringVoice, gain, threshold, ratio, attack, release, window);
}

// 0x82B48D78
void R1_Audio_AudioDSPManager_c_SetBitQuantiseEffect_thunk(float a, float b)
{
    R1_Audio_AudioDSPManager_c_SetBitQuantiseEffect(g_audioSystem->masteringVoice, a, b);
}

// 0x82B48D88
void R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect_thunk(bool enable)
{
    R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect(g_audioSystem->masteringVoice, enable);
}

// 0x82B48728
bool Audio_IsWorkspacePaused(uint32_t workspace)
{
    return g_audioWorkspaceManager->IsPaused(workspace);
}

// 0x82B48CA0. The Xbox also hands over the system, which goes unused.
float Audio_LinearToDecibelsThunk(float volume)
{
    return Audio_LinearToDecibels(volume);
}

// 0x82B48908
void EntityAvatarFxExplodeParts_GetClass_callback_helper_82B48908(void* handle, Entity** entity, int32_t* index)
{
    const uint32_t workspace = g_audioSystem->vf17(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace != 0xFFFFFFFF && source != -1)
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->vf15(source, entity, index);
}

// 0x82B48BA0
void EntityAvatarFxExplodeParts_GetClass_callback_helper_82B48BA0(void* handle, Entity* entity, int32_t index,
                                                                  uint32_t workspace)
{
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace != 0xFFFFFFFF && source != -1)
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->vf14(source, entity, index);
}

// 0x82B48C48
void avatar_Destroy_helper_82B48C48(const Entity* entity)
{
    avatar_Destroy_helper_82B4F950(R1_Audio_util_82222D18(), entity);
}

// 0x82B4F950. Hands the entity to the vf16 of every workspace's sound source manager.
void avatar_Destroy_helper_82B4F950(AudioWorkspaceManager_c* manager, const Entity* entity)
{
    for (const auto& [id, workspace] : manager->workspaces)
        workspace->sourceManager->vf16(entity);
}
