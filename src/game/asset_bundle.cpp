#include "game/asset_bundle.h"

#include <cstdio>
#include <mutex>

#include "assets/content.h"
#include "core/asset_key.h"
#include "core/io/asset_database.h"
#include "core/io/async_core.h"
#include "core/io/bundle_database.h"
#include "core/io/async_file_system.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/io/io_file.h"
#include "core/io/io_queue.h"
#include "core/jobs.h"
#include "core/string_util.h"
#include "core/thread_context.h"
#include "game/havok_setup.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/session.h"
#include "libraries/havok.h"
#include "platform/platform.h"

BundleSlot g_bundleSlots[kBundleSlotCount]; // 0x82DE8D70

namespace
{
constexpr const char* kBundleDirectory = "bundle\\";
} // namespace

// The bundle's id is split after its type byte.
void AssetBundle_BuildPath(char* path, AssetId id)
{
    String_Printf(path, kIoPathSize, "%s%s%02x\\%02x%02x%02x", g_gameRootPath, kBundleDirectory, id >> 24,
                  (id >> 16) & 0xFF, (id >> 8) & 0xFF, id & 0xFF);
}

// 0x8228BEE8. These go in the owner's second list, whether loaded by name or as a dependency.
bool Bundle_IsSpecial(const AssetId* id)
{
    static const AssetId kSpecialBundles[] = {
        AssetId_FromName("aid_bundle_banjox_banjoland_mips", 0),
        AssetId_FromName("aid_bundle_banjox_cpu_mips", 0),
        AssetId_FromName("aid_bundle_banjox_levelcommon_garageonly", 0),
        AssetId_FromName("aid_bundle_banjox_nuttyacres_mips", 0),
        AssetId_FromName("aid_bundle_banjox_spiralmountain_mips", 0),
        AssetId_FromName("aid_bundle_banjox_terrorium_mips", 0),
        AssetId_FromName("aid_bundle_banjox_worldofsport_mips", 0),
    };
    for (const AssetId& special : kSpecialBundles)
    {
        if (Movie_SameAsset(id, &special))
            return true;
    }
    return false;
}

// 0x8228B930. Records the bundle in the owner's lists, then takes a use of its slot.
bool BundleSlots_Acquire(BundleOwner* owner, const AssetId* id, uint8_t* slot, bool dependency)
{
    const bool special = Bundle_IsSpecial(id);
    if (owner)
    {
        if (special)
        {
            for (AssetId& listed : owner->specialBundles)
            {
                if (!listed)
                {
                    listed = *id;
                    owner->hasSpecialBundles = 1;
                    break;
                }
            }
        }
        else if (!dependency)
        {
            bool known = false;
            for (const AssetId& listed : owner->bundles)
            {
                if (Movie_SameAsset(&listed, id))
                {
                    known = true;
                    break;
                }
            }
            for (AssetId& listed : owner->bundles)
            {
                if (!known && !listed)
                {
                    listed = *id;
                    break;
                }
            }
        }
    }

    for (int i = 0; i < kBundleSlotCount; ++i)
    {
        if (Movie_SameAsset(&g_bundleSlots[i], id))
        {
            *slot = static_cast<uint8_t>(i);
            ++g_bundleSlots[i].useCount;
            return false;
        }
    }
    for (int i = 0; i < kBundleSlotCount; ++i)
    {
        if (!g_bundleSlots[i].id)
        {
            *slot = static_cast<uint8_t>(i);
            g_bundleSlots[i].id = *id;
            g_bundleSlots[i].useCount = 1;
            return true;
        }
    }
    return true;
}

// 0x8228BCD8. Returns the uses left, or -1 for the id 0 or an unknown bundle; the slot keeps its id at 0.
int32_t BundleSlots_Release(const AssetId* id)
{
    if (!*id)
        return -1;
    for (BundleSlot& slot : g_bundleSlots)
    {
        if (Movie_SameAsset(id, &slot))
            return static_cast<int32_t>(--slot.useCount);
    }
    return -1;
}

// Port-only: the loop BundleOwner_UnloadSpecialBundles and Level_Destroy inline. Unmounts each loaded bundle nothing uses,
// starting over at slot 1 after each, since unmounting may free the ones it depends on.
void BundleSlots_UnloadUnused()
{
    for (uint32_t i = 0; i < kBundleSlotCount; i = static_cast<uint8_t>(i + 1))
    {
        BundleSlot& slot = g_bundleSlots[i];
        if (slot.useCount || !slot.id)
            continue;
        slot.id = 0;
        IoThread_Kick();
        FileManager_UnmountDatabase(static_cast<uint8_t>(i));
        i = 0;
    }
}

// 0x8228C0A8. With special bundles loaded, drops the texture mips of the models in the owner's own bundles and
// theirs; true when it has any.
bool BundleOwner_DropTextureMips(BundleOwner* owner)
{
    bool any = false;
    if (!owner->hasSpecialBundles)
        return false;
    for (const AssetId& id : owner->bundles)
    {
        if (!id)
            continue;
        if (AssetId_GetType(id) == AssetType_Bundle)
        {
            for (int slot = 0; slot < kBundleSlotCount; ++slot)
            {
                if (Movie_SameAsset(&id, &g_bundleSlots[slot]))
                    BundleDatabase_DropMips(FileManager_FindDatabase(g_fileManager, static_cast<uint8_t>(slot)), true);
            }
        }
        any = true;
    }
    return any;
}

// 0x8228BFF8. BundleOwner_DropTextureMips's undoing: gets the texture mips back.
bool BundleOwner_RestoreTextureMips(BundleOwner* owner)
{
    bool any = false;
    if (!owner->hasSpecialBundles)
        return false;
    for (const AssetId& id : owner->bundles)
    {
        if (!id)
            continue;
        if (AssetId_GetType(id) == AssetType_Bundle)
        {
            for (int slot = 0; slot < kBundleSlotCount; ++slot)
            {
                if (Movie_SameAsset(&id, &g_bundleSlots[slot]))
                    BundleDatabase_RestoreMips(FileManager_FindDatabase(g_fileManager, static_cast<uint8_t>(slot)), true);
            }
        }
        any = true;
    }
    return any;
}

// 0x8228BE30. Releases the owner's special bundles and unmounts those nothing uses any more.
void BundleOwner_UnloadSpecialBundles(BundleOwner* owner)
{
    FileStreamer_WaitForPending(0);
    for (const AssetId& id : owner->specialBundles)
    {
        if (id)
            BundleSlots_Release(&id);
    }
    BundleSlots_UnloadUnused();
}

namespace
{
// The language index's bundle suffix pattern; english for any other index.
const char* LocalizedBundlePattern(int32_t language)
{
    switch (language)
    {
    case 2:
        return "%s_french";
    case 3:
        return "%s_german";
    case 4:
    case 5:
        return "%s_spanish";
    case 6:
        return "%s_italian";
    case 7:
        return "%s_portuguese";
    case 8:
        return "%s_korean";
    case 9:
        return "%s_tradchinese";
    case 11:
        return "%s_japanese";
    case 12:
        return "%s_swedish";
    case 13:
        return "%s_norwegian";
    case 14:
        return "%s_dutch";
    default:
        return "%s_english";
    }
}

// Inlined twice: Havok allocates from the memory on this thread, then the workers are told and answer.
void UseHavokMemory(HavokMemory* memory)
{
    hkMemory_replaceInstance(memory);
    t_havokThreadMemory->ReleaseCachedMemory();
    t_havokThreadMemory->sharedMemory = memory;
    t_threadContext.pendingReplies = 10; // the reply senders' slots: 5 + 4 + 1
    Havok_SetWorkerMemory(memory);
    Jobs_WaitForAcks();
}
} // namespace

// 0x8228B4C0. Loads the bundle named after the base name and the current language.
void AssetBundle_LoadLocalized(BundleOwner* owner, const char* name, bool fromStorage, bool fromUpdate)
{
    char localized[129];
    std::snprintf(localized, sizeof(localized), LocalizedBundlePattern(g_languageIndex), name);
    const AssetId id = AssetId_FromName(localized, 0);
    AssetBundle_Load(owner, &id, true, fromStorage, fromUpdate);
}

// 0x8228B390. Loads the common bundles while Havok allocates from g_commonHavokMemory.
void Game_LoadCommonBundles()
{
    UseHavokMemory(g_commonHavokMemory);
    const AssetId common = AssetId_FromName("aid_bundle_banjox_common", 0);
    AssetId stream = AssetId_FromName("aid_streambundle_banjox_common", 0);
    AssetBundle_Load(nullptr, &common, true, false, false);
    AssetBundle_LoadStream(nullptr, &stream, true);
    stream = AssetId_FromName("aid_bundle_banjoxdlc_titleupdatecommon", 0);
    AssetBundle_Load(nullptr, &stream, false, false, true);
    AssetBundle_LoadLocalized(nullptr, "aid_bundle_banjoxdlc_loctext_common", false, true);
    UseHavokMemory(g_havokMemory);
}

// 0x8228B5F0. Mounts the bundle as a database and waits for it; activate then passes it to BundleDatabase_Activate.
void AssetBundle_Load(BundleOwner* owner, const AssetId* id, bool activate, bool fromStorage, bool fromUpdate)
{
    uint8_t slot = 0xFF;
    char path[kIoPathSize];
    if (fromUpdate)
        String_Printf(path, sizeof(path), "UPDATE:\\%08x", *id);
    else
        AssetBundle_BuildPath(path, *id);

    // With fromStorage, the first player's storage database may supply it through Storage_LoadAssetSync. The DLC's
    // bundles are converted into the content folder with the rest, so those load from there.
    void* storageData = nullptr;
    if (fromStorage && !assets::Content_Has(*id))
    {
        Profile* profile = g_session.players[0];
        if (!profile->isSignedOut && Profile_IsDlcReady(profile))
        {
            const AssetKey key(*id);
            if (FileManager_Contains(&key, Profile_GetDlcDatabase(profile)))
                storageData = Storage_LoadAssetSync(id, g_session.players[0], 0, 1, 0);
        }
    }

    // The Xbox looks for the file in bundle\ or UPDATE:, then in DebugDLC.
    if (!storageData && !assets::Content_Has(*id))
        return;

    if (!BundleSlots_Acquire(owner, id, &slot, false))
    {
        // Already loaded: only its use count went up.
        if (activate)
            BundleDatabase_Activate(FileManager_FindDatabase(g_fileManager, slot));
        IoThread_Kick();
        return;
    }

    AssetRequestData context = {};
    context.slot = slot;
    context.event = platform::CreateAutoResetEvent();
    if (!context.event)
        return;

    IoFileDesc desc;
    desc.bufferOwner = 1;
    desc.path = path;
    IoFile* file = AsyncCore_OpenFile(g_asyncCore, desc, reinterpret_cast<uintptr_t>(&context));

    BundleDatabase database(kBundleDirectory, file, slot, 0, 0, 2, id, g_asyncCore, owner, storageData);
    FileManager_AddDatabase(&database, AssetBundle_OnLoaded, &context);
    IoThread_Kick();
    if (!platform::TryWaitEvent(context.event))
    {
        while (!platform::WaitEventFor(context.event, 1))
            LoadingScreen_KeepAlive();
    }
    platform::DestroyEvent(context.event);

    if (activate)
    {
        if (AssetDatabase* loaded = FileManager_FindDatabase(g_fileManager, context.slot))
            BundleDatabase_Activate(loaded);
    }
}

// 0x8228BAC8. Mounts a stream bundle as a database; with wait set, pumps the loading screen until I/O is idle.
void AssetBundle_LoadStream(BundleOwner* owner, const AssetId* id, bool wait)
{
    uint8_t slot = 0xFF;
    char path[kIoPathSize];
    AssetBundle_BuildPath(path, *id);
    if (!assets::Content_Has(*id))
        return;

    if (!BundleSlots_Acquire(owner, id, &slot, false))
        return;

    IoFileDesc desc;
    desc.bufferOwner = 1;
    desc.path = path;
    IoFile* file = AsyncCore_OpenFile(g_asyncCore, desc, 0);

    StreamBundleDatabase database(kBundleDirectory, file, slot, 0, 0, 2, id, g_asyncCore, owner);
    FileManager_AddDatabase(&database, nullptr, nullptr);
    IoThread_Kick();
    if (wait)
    {
        for (;;)
        {
            bool idle;
            {
                std::lock_guard guard(g_fileManager->lock);
                idle = !FileManager_IsBusy(g_fileManager);
            }
            if (idle && g_fileManager->requests->IsEmpty())
                break;
            LoadingScreen_KeepAlive();
        }
    }
}
