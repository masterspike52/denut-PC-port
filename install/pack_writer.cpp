#include "install/pack_writer.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include "assets/pack.h"
#include "assets/wave_bank_layout.h"
#include "core/packed_bytes.h"

namespace install
{
namespace
{
namespace fs = std::filesystem;
using assets::ContentRow;

constexpr size_t kBatch = 256; // assets built before they're written, which bounds the memory
constexpr uint64_t kDataAlignment = 16;

// The bundles by what their names start with, as a game comes to them: to the title, into the town, then the worlds.
const std::vector<std::string_view> kBundleGroups[] = {
    {"banjox_common", "banjox_ui_frontend_startscreen", "banjoxdlc_titleupdate", "banjoxdlc_loctext_common_english"},
    {"banjox_ui_frontend"},
    {"banjox_showdowntown", "banjox_vehicleblocks", "banjox_actor_npc", "banjox_actor_towns"},
    {"banjox_nuttyacres", "banjox_levelcommon"},
    {"banjoxdlc_garage", "banjoxdlc_loctext_garage_english"},
    {"banjox_spiralmountain"},
    {"banjox_banjoland"},
    {"banjox_cpu"},
    {"banjox_worldofsport"},
    {"banjox_terrorium"},
    {""}, // all others
};

struct PackedBundle
{
    const ContentRow* row;
    std::vector<const ContentRow*> entries;
};

// Assets that load together lie together, for the sake of hard disks.
class LoadingOrder
{
public:
    LoadingOrder(const fs::path& content, const assets::ContentIndex& rows) : index(rows)
    {
        for (const ContentRow& row : index.Rows())
        {
            assets::BundleFile file;
            if ((row.type != "bundle" && row.type != "streambundle") ||
                !assets::ReadBundle(assets::InstalledFile(content, row), &file))
                continue;
            PackedBundle& bundle = bundles.emplace_back(&row);
            const std::string container = std::format("{:08x}", row.id);
            for (const uint32_t id : file.entries)
            {
                const ContentRow* const entry = index.Find(id, container);
                const bool isBank = entry && entry->type == assets::kWaveBankType;
                bundle.entries.push_back(isBank ? index.Find(id, assets::kPackedWaves) : entry);
            }
        }
    }

    std::vector<const ContentRow*> Get()
    {
        // The game opens most wave banks at its start, but reads few of their waves.
        for (const ContentRow& row : index.Rows())
        {
            if (row.type == assets::kWaveBankType && row.container != assets::kPackedWaves)
                Add(&row);
        }
        std::unordered_set<const ContentRow*> bundled;
        for (const PackedBundle& bundle : bundles)
        {
            Add(bundle.row);
            bundled.insert(bundle.entries.begin(), bundle.entries.end());
        }
        for (const std::vector<std::string_view>& group : kBundleGroups)
        {
            AddGroup(group, "bundle", {});
            AddGroup(group, "streambundle", "xuipackage"); // which the menus wait for
            AddGroup(group, "streambundle", "xuicachefile");
            for (const ContentRow& row : index.Rows()) // with the title, what is in no bundle, apart from the waves
            {
                if (&group == kBundleGroups && !bundled.contains(&row) && row.type != assets::kWaveBankType)
                    Add(&row);
            }
            AddGroup(group, "streambundle", {});
            AddGroup(group, "bundle", assets::kWaveBankType); // of which few are played while a world opens
            AddGroup(group, "streambundle", assets::kWaveBankType);
        }
        for (const ContentRow& row : index.Rows())
            Add(&row);
        return order;
    }

private:
    // Those of one type, or all but the waves.
    void AddGroup(const std::vector<std::string_view>& group, std::string_view type, std::string_view ofType)
    {
        for (const std::string_view start : group)
        {
            for (const PackedBundle& bundle : bundles)
            {
                if (bundle.row->type != type || !assets::AssetStem(*bundle.row).starts_with(start))
                    continue;
                for (const ContentRow* const row : bundle.entries)
                {
                    if (row && (ofType.empty() ? row->type != assets::kWaveBankType : row->type == ofType))
                        Add(row);
                }
            }
        }
    }

    void Add(const ContentRow* row)
    {
        // Wave banks have no loader, as XACT reads those itself.
        if ((assets::FindLoader(row->type) || row->type == assets::kWaveBankType) && added.insert(row).second)
            order.push_back(row);
    }

    const assets::ContentIndex& index;
    std::vector<PackedBundle> bundles;
    std::vector<const ContentRow*> order;
    std::unordered_set<const ContentRow*> added;
};

struct Item
{
    const ContentRow* row = nullptr;
    const assets::PackEntry* old = nullptr; // in the pack there was
    assets::PackEntry entry = {};
    std::vector<uint8_t> bytes; // all of it, as the file has it
    bool isBuilt = false;
};

// Adds one of an entry's parts, packed if that saves anything.
void AddPart(const std::vector<uint8_t>& part, bool canPack, std::vector<uint8_t>* out, uint32_t* storedBytes)
{
    const std::vector<uint8_t> packed = canPack ? PackBytes(part) : part;
    const std::vector<uint8_t>& smaller = packed.size() < part.size() ? packed : part;
    out->insert(out->end(), smaller.begin(), smaller.end());
    *storedBytes = static_cast<uint32_t>(smaller.size());
}

void Build(const fs::path& content, Item* item)
{
    const assets::InstalledFile file(content, *item->row);
    assets::BuiltAsset asset;
    if (item->row->type == assets::kWaveBankType)
    {
        const fs::path folder = (content / item->row->file).replace_extension();
        std::vector<uint8_t> json;
        assets::WaveBankLayout bank;
        if (!file.Read(&json) || !bank.FromFiles(json, folder))
            return;
        if (item->row->container != assets::kPackedWaves)
            asset.blob.bytes = bank.Pack();
        else if (!bank.isStreamed && !bank.PackWaves(folder, &asset.blob.bytes))
            return;
    }
    else if (!assets::FindLoader(item->row->type)->build(file, &asset))
    {
        return;
    }
    const std::vector<uint8_t> extra = assets::WriteExtra(asset.blob, &item->entry);
    item->entry.alignment = asset.alignment;
    item->entry.size = asset.size;
    item->entry.gpuSize = asset.gpuSize;
    const bool canPack = item->row->type != assets::kWaveBankType;
    AddPart(asset.blob.bytes, canPack, &item->bytes, &item->entry.storedBytes);
    AddPart(extra, canPack, &item->bytes, &item->entry.storedExtraBytes);
    item->isBuilt = true;
}

void Copy(std::ifstream& from, Item* item)
{
    item->entry = *item->old;
    item->bytes.resize(static_cast<size_t>(item->old->StoredBytes()));
    from.clear();
    from.seekg(static_cast<std::streamoff>(item->old->at));
    from.read(reinterpret_cast<char*>(item->bytes.data()), static_cast<std::streamsize>(item->bytes.size()));
    item->isBuilt = from.good();
}
} // namespace

bool WritePack(const fs::path& content, const std::vector<std::string>& redo, unsigned jobs, Monitor& monitor,
               std::string* why)
{
    monitor.Begin(Step::Pack, 0);
    monitor.SetFile(std::string(assets::kPackFile));
    assets::ContentIndex index;
    if (!index.Load(content / assets::kIndexFile))
    {
        *why = "can't read the index";
        return false;
    }
    std::vector<ContentRow> waves;
    std::copy_if(index.Rows().begin(), index.Rows().end(), std::back_inserter(waves),
                 [](const ContentRow& row) { return row.type == assets::kWaveBankType; });
    for (ContentRow& row : waves)
    {
        row.container = assets::kPackedWaves;
        index.Add(row);
    }
    const fs::path path = content / assets::kPackFile;
    assets::PackTable before;
    before.Load(path);
    const auto findOld = [&](const ContentRow& row) {
        return std::find(redo.begin(), redo.end(), row.type) == redo.end() ? before.Find(row) : nullptr;
    };
    const std::vector<const ContentRow*> order = LoadingOrder(content, index).Get();
    uint64_t last = 0;
    const bool isSame = order.size() == before.Entries().size() &&
                        std::all_of(order.begin(), order.end(), [&](const ContentRow* row) {
                            const assets::PackEntry* const old = findOld(*row);
                            return old && old->at >= std::exchange(last, old->at);
                        });
    if (isSame)
        return true;

    monitor.Begin(Step::Pack, order.size());
    fs::path part = path;
    part += ".part";
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    std::ifstream old(path, std::ios::binary);
    assets::PackHeader header = {assets::kPackMagic, assets::kPackVersion, 0, 0};
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    uint64_t end = sizeof(header);
    const auto align = [&] {
        constexpr char kZeros[kDataAlignment] = {};
        const uint64_t gap = (kDataAlignment - end % kDataAlignment) % kDataAlignment;
        out.write(kZeros, static_cast<std::streamsize>(gap));
        end += gap;
    };

    std::vector<assets::PackEntry> entries;
    size_t failed = 0;
    for (size_t first = 0; first < order.size() && out && !monitor.IsStopping(); first += kBatch)
    {
        std::vector<Item> items(std::min(kBatch, order.size() - first));
        for (size_t i = 0; i < items.size(); ++i)
        {
            items[i].row = order[first + i];
            items[i].old = findOld(*items[i].row);
        }
        std::atomic<size_t> next = 0;
        std::vector<std::thread> workers;
        for (unsigned i = 0; i < std::max(1u, jobs); ++i)
        {
            workers.emplace_back([&] {
                for (size_t at = next++; at < items.size(); at = next++)
                {
                    if (!items[at].old)
                        Build(content, &items[at]);
                    monitor.Add(1);
                }
            });
        }
        for (Item& item : items)
        {
            if (item.old)
                Copy(old, &item);
        }
        for (std::thread& worker : workers)
            worker.join();

        for (Item& item : items)
        {
            if (!item.isBuilt)
            {
                ++failed;
                continue;
            }
            align();
            item.entry.key = assets::PackKey(*item.row);
            item.entry.stamp = assets::PackStamp(*item.row);
            item.entry.at = end;
            out.write(reinterpret_cast<const char*>(item.bytes.data()), static_cast<std::streamsize>(item.bytes.size()));
            end += item.bytes.size();
            entries.push_back(item.entry);
        }
        std::printf("\rpacked %zu of %zu", first + items.size(), order.size());
        std::fflush(stdout);
    }
    std::printf("\n");
    std::error_code error;
    if (monitor.IsStopping())
    {
        out.close();
        fs::remove(part, error);
        return false;
    }

    align();
    std::sort(entries.begin(), entries.end(),
              [](const assets::PackEntry& a, const assets::PackEntry& b) { return a.key < b.key; });
    header.entries = end;
    header.entryCount = entries.size();
    out.write(reinterpret_cast<const char*>(entries.data()),
              static_cast<std::streamsize>(entries.size() * sizeof(assets::PackEntry)));
    out.seekp(0);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.close();
    old.close();
    if (out)
        fs::rename(part, path, error);
    if (!out || error)
    {
        *why = out ? "can't write the pack while denut is running" : "can't write the pack: is the disk full?";
        fs::remove(part, error);
        return false;
    }
    if (failed)
        std::printf("%zu assets left out of the pack\n", failed);
    return true;
}
} // namespace install
