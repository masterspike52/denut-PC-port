#include "game/presence.h"

#include "game/engine.h"
#include "game/profiles.h"
#include "libraries/xam.h"

namespace
{
constexpr uint32_t kPresenceSlots = 15;
}

// 0x821CC008. Remembers the value and, when it changed, queues it in the profile's pad record; the record's maps
// start over when another profile uses the pad.
void Presence_Set_821CC008(Profile* profile, uint32_t id, int32_t value, bool isProperty)
{
    const int32_t pad = profile->padIndex;
    PresenceRecord& record = g_presenceRecords[pad];
    if (record.profile != profile)
    {
        record.contexts.clear();
        record.properties.clear();
    }
    record.profile = profile;

    std::map<uint32_t, int32_t>& values = isProperty ? record.properties : record.contexts;
    bool same = false;
    const auto [it, inserted] = values.try_emplace(id, value);
    if (!inserted)
    {
        same = it->second == value;
        it->second = value;
    }
    if (same)
        return;

    for (PresenceEntry& entry : record.entries)
    {
        if (entry.used)
            continue;
        entry.id = id;
        entry.value = value;
        entry.used = 1;
        entry.xuid = profile->xuid;
        entry.isProperty = isProperty;
        if (!record.isWriting)
            Presence_Flush(static_cast<uint8_t>(pad));
        return;
    }
}

// 0x82285490. Sends the first queued value that belongs to the pad's signed-in user and drops the others before it;
// isWriting tells whether a write went out.
void Presence_Flush(uint8_t pad)
{
    PresenceRecord& record = g_presenceRecords[pad];
    uint64_t xuid;
    XUserGetXUID(pad, &xuid);
    for (uint32_t i = 0; i < kPresenceSlots; ++i)
    {
        PresenceEntry& entry = record.entries[i];
        if (!entry.used)
            continue;
        if (entry.xuid != xuid)
        {
            entry.used = 0;
            continue;
        }
        if (entry.isProperty)
            Presence_util_826EFDE8(pad, entry.id, 4, &entry.value, &record.overlapped);
        else
            Presence_util_826EFD50(pad, entry.id, static_cast<uint32_t>(entry.value), &record.overlapped);
        entry.used = 0;
        record.isWriting = 1;
        return;
    }
    record.isWriting = 0;
}
