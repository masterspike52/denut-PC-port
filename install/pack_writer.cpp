#include "install/pack_writer.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>
#include <thread>
#include <unordered_map>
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
constexpr uint32_t kDataAlignment = 16;
constexpr uint32_t kMostPackBytes = 500'000'000; // then another pack goes on
constexpr std::string_view kOnePackFile = "assets.pack"; // which had everything before version 6

// A pack, and the bundles that it has the assets of by what their names start with. A bundle is in the first that fits.
struct PackPlan
{
    std::string_view name;
    assets::PackUse use;
    std::vector<std::string_view> bundles;
};

// As a game comes to them: to the title, into the town, then the worlds.
enum PackNumber : uint32_t
{
    kCommonPack, // and what the title or the town share with the worlds
    kTitlePack,  // most of it is Spiral Mountain
    kTownPack,
    kSoundPack,
    kSharedPack, // what several worlds have
    kNuttyAcresPack,
    kGaragePack,
    kSpiralMountainPack,
    kBanjolandPack,
    kLogboxPack,
    kJiggoseumPack,
    kTerrariumPack,
    kMenuPack,  // and the credits
    kOtherPack, // tests that the game never loads
    kPackCount,
};
const PackPlan kPacks[] = {
    {"common", assets::PackUse::AtStart,
     {"banjox_common", "banjoxdlc_titleupdate", "banjoxdlc_loctext_common_english", "banjoxdlc_loctext_common",
      "banjoxdlc_dlccommon", "banjox_vehicleblocks", "banjox_actor_"}},
    {"title", assets::PackUse::AtStart,
     {"banjox_ui_frontend_startscreen", "banjox_ui_frontend_houseinterior", "banjox_ui_frontend_main"}},
    {"town", assets::PackUse::AtStart, {"banjox_showdowntown", "banjoxdlc_sdtdlc", "banjoxdlc_loctext_sdtdlc"}},
    {"sounds", assets::PackUse::InParts, {}},
    {"shared", assets::PackUse::WhenNeeded, {"banjox_levelcommon"}},
    {"nutty_acres", assets::PackUse::WhenNeeded, {"banjox_nuttyacres", "banjox_live_nuttyacres"}},
    {"garage", assets::PackUse::WhenNeeded, {"banjoxdlc_garage", "banjoxdlc_loctext_garage"}},
    {"spiral_mountain", assets::PackUse::WhenNeeded, {"banjox_spiralmountain", "banjox_live_spiralmountain"}},
    {"banjoland", assets::PackUse::WhenNeeded, {"banjox_banjoland", "banjox_live_banjoland"}},
    {"logbox", assets::PackUse::WhenNeeded, {"banjox_cpu", "banjox_live_cpu"}},
    {"jiggoseum", assets::PackUse::WhenNeeded, {"banjox_worldofsport", "banjox_live_worldofsport"}},
    {"terrarium", assets::PackUse::WhenNeeded, {"banjox_terrorium", "banjox_live_terrorium"}},
    {"menus", assets::PackUse::WhenNeeded, {"banjox_ui_frontend"}},
    {"other", assets::PackUse::WhenNeeded, {""}},
};
static_assert(std::size(kPacks) == kPackCount);

constexpr uint32_t Bit(uint32_t plan)
{
    return 1u << plan;
}

struct PackedBundle
{
    const ContentRow* row;
    std::vector<const ContentRow*> entries;
};

struct PlacedRow
{
    const ContentRow* row;
    uint32_t plan; // of kPacks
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
                usedBy[bundle.entries.back()] |= Bit(PlanOf(row));
            }
        }
    }

    std::vector<PlacedRow> Get()
    {
        // The game opens most wave banks at its start, but reads few of their waves.
        for (const ContentRow& row : index.Rows())
        {
            if (row.type == assets::kWaveBankType && row.container != assets::kPackedWaves)
                Add(&row);
        }
        for (const PackedBundle& bundle : bundles)
            Add(bundle.row);
        for (const PackPlan& plan : kPacks)
        {
            AddGroup(plan.bundles, "bundle", {});
            AddGroup(plan.bundles, "streambundle", "xuipackage"); // which the menus wait for
            AddGroup(plan.bundles, "streambundle", "xuicachefile");
            for (const ContentRow& row : index.Rows()) // with the title, what is in no bundle, apart from the waves
            {
                if (&plan == kPacks && !usedBy.contains(&row) && row.type != assets::kWaveBankType)
                    Add(&row);
            }
            AddGroup(plan.bundles, "streambundle", {});
            AddGroup(plan.bundles, "bundle", assets::kWaveBankType);
            AddGroup(plan.bundles, "streambundle", assets::kWaveBankType);
        }
        for (const ContentRow& row : index.Rows())
            Add(&row);
        std::stable_sort(order.begin(), order.end(),
                         [](const PlacedRow& a, const PlacedRow& b) { return a.plan < b.plan; });
        return order;
    }

private:
    static uint32_t PlanOf(const ContentRow& bundle)
    {
        const std::string_view name = assets::AssetStem(bundle);
        const auto fits = [&](const PackPlan& plan) {
            return std::any_of(plan.bundles.begin(), plan.bundles.end(),
                               [&](std::string_view start) { return name.starts_with(start); });
        };
        return static_cast<uint32_t>(std::find_if(std::begin(kPacks), std::end(kPacks), fits) - std::begin(kPacks));
    }

    uint32_t PlanFor(const ContentRow* row) const
    {
        if (row->type == assets::kWaveBankType && row->container == assets::kPackedWaves)
            return kSoundPack;
        const auto found = usedBy.find(row);
        if (found == usedBy.end() || found->second & Bit(kCommonPack))
            return kCommonPack;
        uint32_t users = found->second;
        for (const uint32_t rare : {kOtherPack, kMenuPack}) // which don't count when something else has it too
            users = users == Bit(rare) ? users : users & ~Bit(rare);
        if (std::has_single_bit(users))
            return static_cast<uint32_t>(std::countr_zero(users));
        if (users == (Bit(kTitlePack) | Bit(kSpiralMountainPack)))
            return kTitlePack;
        return users & (Bit(kTitlePack) | Bit(kTownPack)) ? kCommonPack : kSharedPack;
    }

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
            order.push_back({row, PlanFor(row)});
    }

    const assets::ContentIndex& index;
    std::vector<PackedBundle> bundles;
    std::unordered_map<const ContentRow*, uint32_t> usedBy; // a bit for each plan that a bundle with the row has
    std::vector<PlacedRow> order;
    std::unordered_set<const ContentRow*> added;
};

struct Item
{
    const ContentRow* row = nullptr;
    uint32_t plan = 0;
    const assets::PackEntry* old = nullptr; // in the packs there were
    bool isCopied = false;                  // from those, instead of being built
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

// Writes the packs one after another, each up to the size that one may have.
class PackFiles
{
public:
    explicit PackFiles(fs::path folder_) : folder(std::move(folder_)) {}

    bool Add(Item* item)
    {
        const uint64_t bytes = item->bytes.size() + kDataAlignment;
        if (files.empty() || item->plan != plan || end + bytes > kMostPackBytes)
        {
            Close();
            Begin(item->plan);
        }
        constexpr char kZeros[kDataAlignment] = {};
        const uint32_t gap = (kDataAlignment - end % kDataAlignment) % kDataAlignment;
        out.write(kZeros, gap);
        end += gap;
        item->entry.key = assets::PackKey(*item->row);
        item->entry.stamp = assets::PackStamp(*item->row);
        item->entry.file = static_cast<uint32_t>(files.size() - 1);
        item->entry.at = end;
        out.write(reinterpret_cast<const char*>(item->bytes.data()), static_cast<std::streamsize>(item->bytes.size()));
        end += static_cast<uint32_t>(item->bytes.size());
        entries.push_back(item->entry);
        for (const uint64_t value : {item->entry.key, item->entry.stamp, item->entry.StoredBytes()})
            header.id = (header.id ^ value) * 0x100000001B3; // FNV-1a's
        return bool(out);
    }

    bool Finish(bool keepsAll)
    {
        Close();
        std::sort(entries.begin(), entries.end(),
                  [](const assets::PackEntry& a, const assets::PackEntry& b) { return a.key < b.key; });
        return isGood && assets::WritePackIndex(folder / assets::kPackIndex, files, entries, keepsAll);
    }

    void Close()
    {
        if (!out.is_open())
            return;
        files.back().id = header.id;
        files.back().bytes = end;
        out.seekp(0);
        out.write(reinterpret_cast<const char*>(&header), sizeof(header));
        out.close();
        isGood &= bool(out);
    }

private:
    void Begin(uint32_t next)
    {
        const PackPlan& named = kPacks[next];
        part = !files.empty() && plan == next ? part + 1 : 1;
        plan = next;
        const std::string name =
            part == 1 ? std::format("{}.pack", named.name) : std::format("{}_{}.pack", named.name, part);
        assets::PackFile& file = files.emplace_back();
        file.use = named.use;
        name.copy(file.name, sizeof(file.name) - 1);
        header = {assets::kPackMagic, assets::kPackVersion, 0};
        end = sizeof(header);
        out.open(folder / file.name, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    }

    const fs::path folder;
    std::vector<assets::PackFile> files;
    std::vector<assets::PackEntry> entries;
    std::ofstream out;
    assets::PackHeader header = {};
    uint32_t end = 0; // of the pack being written
    uint32_t plan = 0;
    int part = 1; // of the plan's packs
    bool isGood = true;
};

fs::path Beside(const fs::path& path, std::string_view ending)
{
    fs::path other = path;
    other += ending;
    return other;
}

// Puts a folder in another's place at once, or only takes that away. It can't while the game has one of its files open.
bool Replace(const fs::path& folder, const fs::path& with)
{
    std::error_code error;
    const fs::path old = Beside(folder, ".old");
    fs::remove_all(old, error);
    if (fs::exists(folder, error))
        fs::rename(folder, old, error);
    if (error)
        return false;
    if (!with.empty())
        fs::rename(with, folder, error);
    if (error)
    {
        std::error_code ignored;
        fs::rename(old, folder, ignored);
        return false;
    }
    fs::remove_all(old, error);
    fs::remove(folder.parent_path() / kOnePackFile, error);
    return true;
}
} // namespace

bool RemovePacks(const fs::path& content, std::string* why)
{
    if (Replace(content / assets::kPackFolder, {}))
        return true;
    *why = "can't remove the old packs while denut is running";
    return false;
}

bool WritePacks(const Options& options, Monitor& monitor, std::string* why)
{
    const fs::path& content = options.out;
    const bool keepsAll = options.keepsAll;
    monitor.Begin(Step::Pack, 0);
    monitor.SetFile(std::string(assets::kPackIndex));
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
    const fs::path folder = content / assets::kPackFolder;
    assets::PackTable before;
    before.Load(content);
    std::vector<std::ifstream> old(before.Files().size());
    for (size_t i = 0; i < old.size(); ++i)
        before.Open(i, &old[i]);
    const auto findOld = [&](const ContentRow& row) {
        const assets::PackEntry* const entry = before.Find(row);
        return entry && old[entry->file].is_open() ? entry : nullptr;
    };
    const auto isRedone = [&](const ContentRow& row) {
        return options.packsAnew || std::find(options.redo.begin(), options.redo.end(), row.type) != options.redo.end();
    };
    const std::vector<PlacedRow> order = LoadingOrder(content, index).Get();
    uint64_t last = 0;
    const bool isSame =
        order.size() == before.Entries().size() &&
        std::all_of(order.begin(), order.end(), [&](const PlacedRow& placed) {
            const assets::PackEntry* const entry = findOld(*placed.row);
            if (!entry || isRedone(*placed.row) ||
                !std::string_view(before.Files()[entry->file].name).starts_with(kPacks[placed.plan].name))
                return false;
            const uint64_t at = uint64_t{entry->file} << 32 | entry->at;
            return at >= std::exchange(last, at);
        });
    std::error_code error;
    if (isSame && before.KeepsAll() == keepsAll)
        return true;
    if (isSame)
    {
        const fs::path path = folder / assets::kPackIndex;
        const fs::path newPath = Beside(path, ".part");
        const bool isWritten = assets::WritePackIndex(newPath, before.Files(), before.Entries(), keepsAll);
        if (isWritten)
            fs::rename(newPath, path, error);
        if (!isWritten || error)
            *why = "can't write the packs' index";
        return isWritten && !error;
    }

    monitor.Begin(Step::Pack, order.size());
    const fs::path part = Beside(folder, ".part");
    fs::remove_all(part, error);
    fs::create_directories(part, error);
    PackFiles files(part);
    bool isWritten = true;
    size_t failed = 0;
    for (size_t first = 0; first < order.size() && isWritten && !monitor.IsStopping(); first += kBatch)
    {
        std::vector<Item> items(std::min(kBatch, order.size() - first));
        for (size_t i = 0; i < items.size(); ++i)
        {
            items[i].row = order[first + i].row;
            items[i].plan = order[first + i].plan;
            items[i].old = findOld(*items[i].row);
            items[i].isCopied = items[i].old && !isRedone(*items[i].row);
        }
        monitor.SetFile(std::format("{}.pack", kPacks[items[0].plan].name));
        std::atomic<size_t> next = 0;
        std::vector<std::thread> workers;
        for (unsigned i = 0; i < std::max(1u, options.jobs); ++i)
        {
            workers.emplace_back([&] {
                for (size_t at = next++; at < items.size(); at = next++)
                {
                    if (!items[at].isCopied)
                        Build(content, &items[at]);
                    monitor.Add(1);
                }
            });
        }
        for (Item& item : items)
        {
            if (item.isCopied)
                Copy(old[item.old->file], &item);
        }
        for (std::thread& worker : workers)
            worker.join();

        for (Item& item : items)
        {
            if (!item.isBuilt && item.old && !item.isCopied) // its files are gone or broken
                Copy(old[item.old->file], &item);
            if (!item.isBuilt)
            {
                ++failed;
                continue;
            }
            isWritten = isWritten && files.Add(&item);
        }
        std::printf("\rpacked %zu of %zu", first + items.size(), order.size());
        std::fflush(stdout);
    }
    std::printf("\n");
    old.clear();
    if (monitor.IsStopping())
    {
        files.Close();
        fs::remove_all(part, error);
        return false;
    }
    isWritten = files.Finish(keepsAll) && isWritten;
    if (!isWritten || !Replace(folder, part))
    {
        *why = isWritten ? "can't write the packs while denut is running" : "can't write the packs: is the disk full?";
        fs::remove_all(part, error);
        return false;
    }
    if (failed)
        std::printf("%zu assets left out of the packs\n", failed);
    return true;
}
} // namespace install
