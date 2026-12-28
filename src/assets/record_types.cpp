#include "assets/record_types.h"

namespace assets
{
namespace
{
constexpr RecordType kRecordTypes[] = {
    {"3dgpuparticleeffect", 2, Visit3dGpuParticleEffect},
    {"actorgoals", 2, VisitActorGoals},
    {"aidlist", 1, VisitAidList},
    {"anim", 2, VisitAnimAsset},
    {"animevents", 2, VisitAnimEvents},
    {"animtable", 2, VisitAnimTable},
    {"avatarhavokdata", 2, VisitAvatarHavokData},
    {"blobsdropleteffect", 2, VisitBlobsDropletEffect},
    {"callout", 2, VisitCallout},
    {"challenge", 2, VisitChallenge},
    {"chardata", 2, VisitCharData},
    {"compositeeffect", 2, VisitCompositeEffect},
    {"cutcam", 2, VisitCutCam},
    {"cutscene", 2, VisitCutscene},
    {"cutsceneevents", 2, VisitCutsceneEvents},
    {"dialog", 2, VisitDialog},
    {"explosioneffect", 2, VisitExplosionEffect},
    {"font", 2, VisitFont},
    {"fxcamshake", 2, VisitFxCamShake},
    {"fxemitter", 2, VisitFxEmitter},
    {"fxparticle", 2, VisitFxParticle},
    {"fxrumble", 2, VisitFxRumble},
    {"garagetutorial", 1, VisitGarageTutorial},
    {"gpuparticleeffect", 2, VisitGpuParticleEffect},
    {"level", 1, VisitLevel},
    {"marker", 2, VisitMarker},
    {"misc", 2, VisitMisc},
    {"objparams", 2, VisitObjParams},
    {"pathenginepreprocess", 1, VisitPathEnginePreprocess},
    {"script", 2, VisitScript},
    {"scripttable", 2, VisitScriptTable},
    {"statetable", 2, VisitStateTable},
    {"texture", 2, VisitTexture},
    {"vehicle", 2, VisitVehicle},
    {"xcuelist", 2, VisitXCueList},
    {"xlsdata", 1, VisitXlsData},
    {"xuicachefile", 2, VisitXuiCacheFile},
    {"xuiloadlist", 2, VisitXuiLoadList},
    {"xuipackage", 1, VisitXuiPackage},
};
} // namespace

std::span<const RecordType> RecordTypes()
{
    return kRecordTypes;
}

const RecordType* FindRecordType(std::string_view name)
{
    for (const RecordType& type : kRecordTypes)
    {
        if (type.name == name)
            return &type;
    }
    return nullptr;
}
} // namespace assets
