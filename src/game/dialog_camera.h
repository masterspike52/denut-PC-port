#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

struct Camera;
struct Dialog;
struct DialogLine;
struct Dialog_100_00;
struct Entity;
struct UIScene;

// Loads a dialog actor's asset into a shared reference with one count.
Dialog_100_00* WorldHook7_util_823E9610(const AssetId* id); // 0x823E9610
// The index of the name among the 33 dbCharData_Id names, 33 when it isn't one.
int32_t Class8215F948_util(const char* name); // 0x823E97D0
// The dialog actor of the first character_info_mapping record whose object type is type, or null.
Dialog_100_00* EntityAvatarShowDownTownLOGsPalace_util(int32_t type); // 0x82546478

// The point a camera looks at on the actor: its asset's lookAtPoint through the entity's frame.
Vec4 WorldHook7_shared_82546E70(const Dialog_100_00* actor, Entity* entity); // 0x82546E70
// Places the camera before the entity, size times 4 out (halved with half) plus extra; false without an entity.
bool WorldHook7_shared_82546930(Entity* entity, const Dialog_100_00* actor, Vec4* eye, Vec4* target, float* size,
                                int32_t half, float extra); // 0x82546930
// Turns the eye about the target by 45, -45 and 85 degrees until a sphere cast reaches it; puts it back if none does.
void WorldHook7_shared_helper(Entity* entity, Vec4* eye, const Vec4* target); // 0x82547168
// Points the camera from the eye at the target and sets its clip planes about the distance; in a dialog's world it
// takes the underwater flag instead while the eye is under water.
void WorldHook7_shared_82546FE0(Dialog* dialog, Camera* camera, const Vec4* eye, const Vec4* target,
                                float size); // 0x82546FE0
// Puts the entities a sphere cast from the eye meets on the way to either actor on the dialog's lists to hide.
bool WorldHook7_shared_82546BD0(Dialog* dialog, const Dialog_100_00* actor, Entity* entity, Entity* other,
                                const Vec4* eye); // 0x82546BD0
void WorldHook7_shared(Dialog* dialog, Camera* camera, Entity* entity, const Dialog_100_00* actor, int32_t half,
                       float extra); // 0x82546B38
// Over the speaker's shoulder: the asset's cameraOffset turned to face the other entity, or 5 ahead without one.
bool WorldHook7_helper_82546508(Entity* speaker, const Dialog_100_00* actor, Entity* other, Vec4* eye, Vec4* target,
                                float* size); // 0x82546508
void WorldHook7_helper_82546A80(Dialog* dialog, Camera* camera, Entity* speaker, const Dialog_100_00* actor,
                                Entity* other); // 0x82546A80
// Side on to the pair, or to the speaker alone, turned by angle degrees more; left picks the side.
bool WorldHook7_helper_825466E8(Entity* speaker, Entity* other, Vec4* eye, Vec4* target, float* size, int32_t left,
                                float extra, int32_t angle); // 0x825466E8

void WorldHook7_helper_823ED3C8(DialogLine* line, Dialog* dialog); // 0x823ED3C8, frames the line's camera
void WorldHook7_helper_825CC878(UIScene* scene);                   // 0x825CC878, scene 33
void WorldHook7_helper_825CEA60(UIScene* scene);                   // 0x825CEA60, scene 75
