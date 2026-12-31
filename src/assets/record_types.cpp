#include "assets/record_types.h"

namespace assets
{
namespace
{
constexpr RecordType kRecordTypes[] = {
    {"3dgpuparticleeffect", 3, Visit3dGpuParticleEffect},
    {"actorgoals", 3, VisitActorGoals},
    {"aidlist", 1, VisitAidList},
    {"anim", 3, VisitAnimAsset},
    {"animevents", 3, VisitAnimEvents},
    {"animtable", 3, VisitAnimTable},
    {"avatarhavokdata", 3, VisitAvatarHavokData},
    {"blobsdropleteffect", 3, VisitBlobsDropletEffect},
    {"callout", 3, VisitCallout},
    {"challenge", 3, VisitChallenge},
    {"chardata", 2, VisitCharData},
    {"compositeeffect", 2, VisitCompositeEffect},
    {"cutcam", 2, VisitCutCam},
    {"cutscene", 2, VisitCutscene},
    {"cutsceneevents", 3, VisitCutsceneEvents},
    {"dialog", 2, VisitDialog},
    {"explosioneffect", 3, VisitExplosionEffect},
    {"font", 2, VisitFont},
    {"fxcamshake", 2, VisitFxCamShake},
    {"fxemitter", 3, VisitFxEmitter},
    {"fxparticle", 2, VisitFxParticle},
    {"fxrumble", 2, VisitFxRumble},
    {"garagetutorial", 2, VisitGarageTutorial},
    {"gpuparticleeffect", 3, VisitGpuParticleEffect},
    {"level", 1, VisitLevel},
    {"marker", 3, VisitMarker},
    {"misc", 3, VisitMisc},
    {"objparams", 3, VisitObjParams},
    {"pathenginepreprocess", 2, VisitPathEnginePreprocess},
    {"script", 3, VisitScript},
    {"scripttable", 2, VisitScriptTable},
    {"statetable", 2, VisitStateTable},
    {"texture", 3, VisitTexture},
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
