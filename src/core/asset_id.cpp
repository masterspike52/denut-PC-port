#include "core/asset_id.h"

#include <cstring>

namespace
{
// 0x82D86930
const AssetSubVersion kMiscVersions[] = {
    {"actorswim", 0.01f},
    {"actorvehiclereq", 0.06f},
    {"camera", 0.2f},
    {"challenge", 0.01f},
    {"scene", 0.13f},
    {"live", 0.17f},
    {"test", 0.03f},
    {"garageinstructions", 0.07f},
    {"audio", 0.01f},
    {"surfacetables", 0.04f},
    {"gameassetref", 0.02f},
    {"vehiclesample", 0.12f},
    {"vehicleblockglobals", 0.06f},
    {"dialogmapping", 0.06f},
    {"vehicle", 0.07f},
    {"challengesfx", 0.03f},
    {"specospyparams", 0.02f},
    {"pathengine", 0.02f},
    {"commonshop", 0.07f},
    {"frontendsfx", 0.04f},
    {"havok", 0.05f},
    {"garagegrouping", 0.02f},
    {"showdowntownsettings", 0.07f},
    {"unlockablelist", 0.03f},
    {"statsheet", 0.02f},
    {"blockset", 0.01f},
    {"acts", 0.01f},
    {"flocking", 0.01f},
    {"vehicleblockdamagelevels", 0.02f},
    {"infopoint", 0.02f},
    {"credits", 0.02f},
    {"effectsfx", 0.01f},
};

// 0x82D86880
const AssetSubVersion kObjParamsVersions[] = {
    {"actor", 0.04f},
    {"actorbody", 0.04f},
    {"actormind", 0.05f},
    {"actormove", 0.01f},
    {"actorstate", 0.47f},
    {"actorstrategy", 0.69f},
    {"avatar", 0.16f},
    {"camera", 0.16f},
    {"checkpoint", 0.03f},
    {"collectable", 0.05f},
    {"garage", 0.1f},
    {"gamesphere", 0.15f},
    {"generator", 0.08f},
    {"jiggyframe", 0.11f},
    {"portal", 0.09f},
    {"props", 0.62f},
    {"rope", 0.02f},
    {"scenecontrol", 0.15f},
    {"spheredock", 0.02f},
    {"incidentals", 0.03f},
    {"vehicleblock", 0.31f},
    {"vehicle", 0.01f},
};

// 0x82D86A30
const AssetSubVersion kStateTableVersions[] = {
    {"actor", 0.48f},
};

// 0x820CDAD8
const AssetTypeInfo kAssetTypes[AssetType_Count] = {
    {"vehicle", 3.32f, nullptr, 0},
    {"texture", 2.54f, nullptr, 0},
    {"anim", 2.63f, nullptr, 0},
    {"pfont", 2.23f, nullptr, 0},
    {"model", 5.42f, nullptr, 0},
    {"havok", 1.18f, nullptr, 0},
    {"animevents", 3.38f, nullptr, 0},
    {"pathengine", 1.02f, nullptr, 0},
    {"cutscene", 3.5f, nullptr, 0},
    {"cutsceneevents", 3.47f, nullptr, 0},
    {"movie", 2.0f, nullptr, 0},
    {"misc", 9.73f, kMiscVersions, 32},
    {"actorgoals", 4.38f, nullptr, 0},
    {"marker", 4.67f, nullptr, 0},
    {"callout", 3.49f, nullptr, 0},
    {"aidlist", 3.29f, nullptr, 0},
    {"accessorymodel", 5.42f, nullptr, 0},
    {"loctext", 2.33f, nullptr, 0},
    {"xwavebank", 4.54f, nullptr, 0},
    {"xwavebankloc", 4.54f, nullptr, 0},
    {"avatarhavokdata", 3.1f, nullptr, 0},
    {"xcuelist", 5.89f, nullptr, 0},
    {"font", 2.63f, nullptr, 0},
    {"vehicleblockdata", 3.11f, nullptr, 0},
    {"astarregion", 1.0f, nullptr, 0},
    {"script", 4.9f, nullptr, 0},
    {"actorattribs", 3.32f, nullptr, 0},
    {"fxemitter", 3.38f, nullptr, 0},
    {"fxparticle", 3.29f, nullptr, 0},
    {"fxrumble", 3.28f, nullptr, 0},
    {"fxcamshake", 3.13f, nullptr, 0},
    {"objparams", 10.97f, kObjParamsVersions, 22},
    {"animtable", 3.35f, nullptr, 0},
    {"attackdata", 3.13f, nullptr, 0},
    {"hitreaction", 3.13f, nullptr, 0},
    {"scripttable", 3.22f, nullptr, 0},
    {"statetable", 3.88f, kStateTableVersions, 1},
    {"livesessionparams", 3.13f, nullptr, 0},
    {"livetemplate", 3.13f, nullptr, 0},
    {"lightprobes", 1.03f, nullptr, 0},
    {"uimenuitems", 3.25f, nullptr, 0},
    {"uipageselect", 3.13f, nullptr, 0},
    {"xuipackage", 7.06f, nullptr, 0},
    {"xuicachefile", 4.5f, nullptr, 0},
    {"xuiscene", 5.47f, nullptr, 0},
    {"xuiskin", 4.48f, nullptr, 0},
    {"xuifont", 4.17f, nullptr, 0},
    {"xuiloadlist", 4.27f, nullptr, 0},
    {"xuiextension", 4.18f, nullptr, 0},
    {"truetypefont", 2.01f, nullptr, 0},
    {"entrypoint", 3.14f, nullptr, 0},
    {"taggroup", 3.17f, nullptr, 0},
    {"vincedata", 1.02f, nullptr, 0},
    {"xlsdata", 3.77f, nullptr, 0},
    {"xmv", 1.03f, nullptr, 0},
    {"luascript", 1.14f, nullptr, 0},
    {"astar", 1.0f, nullptr, 0},
    {"testingtasks", 3.34f, nullptr, 0},
    {"actionxls", 1.41f, nullptr, 0},
    {"action", 3.45f, nullptr, 0},
    {"skeleton", 3.18f, nullptr, 0},
    {"challenge", 4.23f, nullptr, 0},
    {"pip", 3.34f, nullptr, 0},
    {"turningcircle", 3.23f, nullptr, 0},
    {"modelextras", 5.42f, nullptr, 0},
    {"vertexshader", 1.07f, nullptr, 0},
    {"pixelshader", 1.12f, nullptr, 0},
    {"dialog", 3.24f, nullptr, 0},
    {"chardata", 3.14f, nullptr, 0},
    {"gpuparticleeffect", 3.31f, nullptr, 0},
    {"cutcam", 3.06f, nullptr, 0},
    {"blobsdropleteffect", 3.07f, nullptr, 0},
    {"explosioneffect", 3.04f, nullptr, 0},
    {"garagetutorial", 3.09f, nullptr, 0},
    {"3dgpuparticleeffect", 3.09f, nullptr, 0},
    {"compositeeffect", 3.04f, nullptr, 0},
    {"bundlebodge", 3.03f, nullptr, 0},
    {"ddstexture", 1.04f, nullptr, 0},
    {"pathenginepreprocess", 1.02f, nullptr, 0},
    {"bundle", -1.0f, nullptr, 0},
    {"streambundle", -1.0f, nullptr, 0},
    {"replay", 1.01f, nullptr, 0},
    {"aidfilter", 1.01f, nullptr, 0},
    {"xuifontcachemeta", 4.13f, nullptr, 0},
    {"xuifontcachefont", 4.13f, nullptr, 0},
    {"multiplayerseries", 1.01f, nullptr, 0},
    {"versionedmultiplayerseries", 1.01f, nullptr, 0},
    {"level", 1.01f, nullptr, 0},
};

// 0x820CD6D8: the standard reflected CRC-32 table (polynomial 0xEDB88320).
struct Crc32Table
{
    uint32_t entries[256];

    constexpr Crc32Table() : entries()
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t crc = i;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
            entries[i] = crc;
        }
    }
};

constexpr Crc32Table kCrc32Table;
}

// 0x82BF3CA0
const AssetTypeInfo* AssetType_Get(uint32_t type)
{
    return &kAssetTypes[type];
}

// 0x82BF3C38. Puts the type in the id's top 8 bits.
AssetId* Common_util_82BF3C38(AssetId* id, uint32_t type)
{
    *id = (type << 24) | (*id & 0xFFFFFF);
    return id;
}

// 0x82BF3D40. Sums every versioned type and part, so a bundle goes stale when any of them changes.
float AssetType_SumOfVersions()
{
    float total = 0.0f;
    for (uint32_t type = 0; type < AssetType_Count; ++type)
    {
        const AssetTypeInfo* info = AssetType_Get(type);
        if (info->version == -1.0f)
            continue;

        // Two accumulators, as the Xbox build unrolls the loop, so the rounding matches.
        float even = 0.0f;
        float odd = 0.0f;
        float last = info->version + total;
        uint32_t i = 0;
        for (; i + 1 < info->subVersionCount; i += 2)
        {
            even += info->subVersions[i].version;
            odd += info->subVersions[i + 1].version;
        }
        if (i < info->subVersionCount)
            last += info->subVersions[i].version;
        total = (odd + even) + last;
    }
    return total;
}

// 0x82BF3EA8
float AssetType_GetVersion(uint32_t type)
{
    const AssetTypeInfo* info = AssetType_Get(type);
    if (info->version == -1.0f)
        return AssetType_SumOfVersions();
    return info->version;
}

// 0x82BF3E08. The Xbox returns a leftover register for an unknown name; its only callers pass known ones.
float BundleDatabase_util_82BF3E08(const char* typeName)
{
    for (uint32_t type = 0; type < AssetType_Count; ++type)
    {
        if (std::strcmp(AssetType_Get(type)->name, typeName) == 0)
            return AssetType_GetVersion(type);
    }
    return 0.0f;
}

// 0x82BF3CB8
uint32_t AssetType_FromName(const char* name)
{
    for (uint32_t type = 0; type < AssetType_Count; ++type)
    {
        if (std::strcmp(AssetType_Get(type)->name, name) == 0)
            return type;
    }
    return AssetType_Count;
}

// 0x82BF3C48; the cursor ends one past the '_', even when the token ran to the end of the string.
void AssetId_ReadNameToken(const char** cursor, char* out)
{
    const char* start = *cursor;
    uint32_t length = 0;
    for (const char* c = start; *c && *c != '_'; ++c)
        out[length++] = *c;

    out[length] = '\0';
    *cursor = start + length + 1;
}

// 0x82BF3EE0
AssetId AssetId_FromName(const char* name, char terminator)
{
    if (!*name)
        return 0;

    uint32_t typeBits = 0;
    uint32_t hashMask = 0xFFFFFFFFu;
    if (name[0] == 'a' && name[1] == 'i' && name[2] == 'd' && name[3] == '_')
    {
        char typeName[32] = {};
        const char* cursor = name + 4;
        AssetId_ReadNameToken(&cursor, typeName);
        name = cursor;
        typeBits = AssetType_FromName(typeName) << 24;
        hashMask = 0x00FFFFFFu;
    }

    // XACT cue names are upper-cased in place, then the first 10 characters are skipped.
    if (std::strstr(name, "XACT_CUE_"))
    {
        for (char* c = const_cast<char*>(name); *c; ++c)
        {
            if (*c >= 'a' && *c <= 'z')
                *c = static_cast<char>(*c - 0x20);
        }
        name += 10;
    }

    uint32_t crc = 0xFFFFFFFFu;
    for (const char* c = name; *c && *c != terminator; ++c)
        crc = kCrc32Table.entries[(crc ^ static_cast<uint8_t>(*c)) & 0xFF] ^ (crc >> 8);

    return (crc & hashMask) | typeBits;
}

// 0x82244398
bool Movie_SameAsset(const void* a, const void* b)
{
    return *static_cast<const uint32_t*>(a) == *static_cast<const uint32_t*>(b);
}
