#pragma once

#include <cstdint>

// Asset type indices, named by the type table's own strings (0x820CDAD8).
enum AssetType : uint32_t
{
    AssetType_Vehicle,
    AssetType_Texture,
    AssetType_Anim,
    AssetType_PFont,
    AssetType_Model,
    AssetType_Havok,
    AssetType_AnimEvents,
    AssetType_PathEngine,
    AssetType_Cutscene,
    AssetType_CutsceneEvents,
    AssetType_Movie,
    AssetType_Misc,
    AssetType_ActorGoals,
    AssetType_Marker,
    AssetType_Callout,
    AssetType_AidList,
    AssetType_AccessoryModel,
    AssetType_LocText,
    AssetType_XWaveBank,
    AssetType_XWaveBankLoc,
    AssetType_AvatarHavokData,
    AssetType_XCueList,
    AssetType_Font,
    AssetType_VehicleBlockData,
    AssetType_AStarRegion,
    AssetType_Script,
    AssetType_ActorAttribs,
    AssetType_FxEmitter,
    AssetType_FxParticle,
    AssetType_FxRumble,
    AssetType_FxCamShake,
    AssetType_ObjParams,
    AssetType_AnimTable,
    AssetType_AttackData,
    AssetType_HitReaction,
    AssetType_ScriptTable,
    AssetType_StateTable,
    AssetType_LiveSessionParams,
    AssetType_LiveTemplate,
    AssetType_LightProbes,
    AssetType_UiMenuItems,
    AssetType_UiPageSelect,
    AssetType_XuiPackage,
    AssetType_XuiCacheFile,
    AssetType_XuiScene,
    AssetType_XuiSkin,
    AssetType_XuiFont,
    AssetType_XuiLoadList,
    AssetType_XuiExtension,
    AssetType_TrueTypeFont,
    AssetType_EntryPoint,
    AssetType_TagGroup,
    AssetType_VinceData,
    AssetType_XlsData,
    AssetType_Xmv,
    AssetType_LuaScript,
    AssetType_AStar,
    AssetType_TestingTasks,
    AssetType_ActionXls,
    AssetType_Action,
    AssetType_Skeleton,
    AssetType_Challenge,
    AssetType_Pip,
    AssetType_TurningCircle,
    AssetType_ModelExtras,
    AssetType_VertexShader,
    AssetType_PixelShader,
    AssetType_Dialog,
    AssetType_CharData,
    AssetType_GpuParticleEffect,
    AssetType_CutCam,
    AssetType_BlobsDropletEffect,
    AssetType_ExplosionEffect,
    AssetType_GarageTutorial,
    AssetType_3dGpuParticleEffect,
    AssetType_CompositeEffect,
    AssetType_BundleBodge,
    AssetType_DdsTexture,
    AssetType_PathEnginePreprocess,
    AssetType_Bundle,
    AssetType_StreamBundle,
    AssetType_Replay,
    AssetType_AidFilter,
    AssetType_XuiFontCacheMeta,
    AssetType_XuiFontCacheFont,
    AssetType_MultiplayerSeries,
    AssetType_VersionedMultiplayerSeries,
    AssetType_Level,

    AssetType_Count, // 88, also what AssetType_FromName returns for an unknown name
};

// A versioned part of a type's data, such as one objparams class.
struct AssetSubVersion
{
    const char* name;
    float version;
};

struct AssetTypeInfo
{
    const char* name;
    float version; // -1 for the bundle types, which use AssetType_SumOfVersions
    const AssetSubVersion* subVersions;
    uint32_t subVersionCount;
};

// An asset id is the name's CRC-32; an "aid_<type>_" prefix puts the type in the top 8 bits.
using AssetId = uint32_t;

// Inlined everywhere: the type byte, where the id 0 counts as AssetType_Count.
inline uint32_t AssetId_GetType(AssetId id)
{
    return id ? id >> 24 : AssetType_Count;
}

const AssetTypeInfo* AssetType_Get(uint32_t type);           // 0x82BF3CA0
AssetId* Common_util_82BF3C38(AssetId* id, uint32_t type);   // 0x82BF3C38
float AssetType_SumOfVersions();                             // 0x82BF3D40
float AssetType_GetVersion(uint32_t type);                   // 0x82BF3EA8
float BundleDatabase_util_82BF3E08(const char* typeName);    // 0x82BF3E08, the version of the named type
uint32_t AssetType_FromName(const char* name);               // 0x82BF3CB8
void AssetId_ReadNameToken(const char** cursor, char* out);  // 0x82BF3C48
AssetId AssetId_FromName(const char* name, char terminator); // 0x82BF3EE0
bool Movie_SameAsset(const void* a, const void* b);          // 0x82244398, compares the first words
