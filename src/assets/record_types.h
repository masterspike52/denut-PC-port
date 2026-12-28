#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "assets/codec.h"

namespace assets
{
// An asset type installed as JSON, content/<name>/<id>.json, and built back into its record when the game loads it.
struct RecordType
{
    std::string_view name;    // the game's name for the type
    uint32_t version;         // raise it when the JSON changes: the installer converts the type again
    Codec::Visitor visit;     // visits the whole asset; its keys are the fields of the game's structs
};

std::span<const RecordType> RecordTypes();
const RecordType* FindRecordType(std::string_view name);

// Each in types/<type>.cpp. tools/assets/check_types.py runs these files as they are against the game's assets, so
// they keep to plain calls, constants, ifs and loops.
void Visit3dGpuParticleEffect(Codec& c, uint32_t at);
void VisitActorGoals(Codec& c, uint32_t at);
void VisitAidList(Codec& c, uint32_t at);
void VisitAnimAsset(Codec& c, uint32_t at);
void VisitAnimEvents(Codec& c, uint32_t at);
void VisitAnimTable(Codec& c, uint32_t at);
void VisitAvatarHavokData(Codec& c, uint32_t at);
void VisitBlobsDropletEffect(Codec& c, uint32_t at);
void VisitCallout(Codec& c, uint32_t at);
void VisitChallenge(Codec& c, uint32_t at);
void VisitCharData(Codec& c, uint32_t at);
void VisitCompositeEffect(Codec& c, uint32_t at);
void VisitCutCam(Codec& c, uint32_t at);
void VisitCutscene(Codec& c, uint32_t at);
void VisitCutsceneEvents(Codec& c, uint32_t at);
void VisitDialog(Codec& c, uint32_t at);
void VisitExplosionEffect(Codec& c, uint32_t at);
void VisitFont(Codec& c, uint32_t at);
void VisitFxCamShake(Codec& c, uint32_t at);
void VisitFxEmitter(Codec& c, uint32_t at);
void VisitFxParticle(Codec& c, uint32_t at);
void VisitFxRumble(Codec& c, uint32_t at);
void VisitGarageTutorial(Codec& c, uint32_t at);
void VisitGpuParticleEffect(Codec& c, uint32_t at);
void VisitLevel(Codec& c, uint32_t at);
void VisitMarker(Codec& c, uint32_t at);
void VisitMisc(Codec& c, uint32_t at);
void VisitObjParams(Codec& c, uint32_t at);
void VisitPathEnginePreprocess(Codec& c, uint32_t at);
void VisitScript(Codec& c, uint32_t at);
void VisitScriptTable(Codec& c, uint32_t at);
void VisitStateTable(Codec& c, uint32_t at);
void VisitTexture(Codec& c, uint32_t at);
void VisitVehicle(Codec& c, uint32_t at);
void VisitXCueList(Codec& c, uint32_t at);
void VisitXlsData(Codec& c, uint32_t at);
void VisitXuiCacheFile(Codec& c, uint32_t at);
void VisitXuiLoadList(Codec& c, uint32_t at);
void VisitXuiPackage(Codec& c, uint32_t at);
} // namespace assets
