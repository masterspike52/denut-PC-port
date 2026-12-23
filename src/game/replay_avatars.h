#pragma once

struct Entity;
struct LevelScript;
struct ModelInstance;

// An avatar leaving the replay: the handles a recording keeps for it, and the objects a playback made for it.
// A null script means Level_CurrentScript's.
void Replay_UnregisterAvatar(LevelScript* script, Entity* avatar);       // 0x82528F70
void ReplayObjects_RemoveForAvatar(LevelScript* script, Entity* avatar); // 0x825186A8
// Removes the handles of the model's effects, and of the models attached to it.
void avatar_shared_helper_8252F718(LevelScript* script, const ModelInstance* model); // 0x8252F718
