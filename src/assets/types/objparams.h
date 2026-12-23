#pragma once

#include <cstdint>
#include <span>

#include "assets/codec.h"

namespace assets
{
// An object class by the objDefId_ name its assets carry; size is what the class's size step gives for its params.
struct ObjParamsClass
{
    const char* name;
    uint32_t size;
    Codec::Visitor visit; // all past ObjCreateParams, its parent class's fields first
};

// Each in objparams_<group>.cpp.
std::span<const ObjParamsClass> ActorParamsClasses();
std::span<const ObjParamsClass> AvatarParamsClasses();
std::span<const ObjParamsClass> BlockParamsClasses();
std::span<const ObjParamsClass> PropsParamsClasses();
std::span<const ObjParamsClass> SceneParamsClasses();
std::span<const ObjParamsClass> StateParamsClasses();
std::span<const ObjParamsClass> StrategyParamsClasses();

// What several groups share: AvatarParams, Entity_1390_Record, VehicleEditorParams, and one name of a list of them.
void VisitAvatarParams(Codec& c, uint32_t at);
void VisitParamsSound(Codec& c, uint32_t at);
void VisitParamsEditor(Codec& c, uint32_t at);
void VisitParamsName(Codec& c, uint32_t at);
} // namespace assets
