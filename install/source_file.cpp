#include "install/source_file.h"

#include <cstring>
#include <format>
#include <utility>

#include "core/asset_id.h"
#include "install/big_endian.h"

namespace install
{
namespace
{
constexpr uint32_t kBundleHeaderBytes = 24;       // BundleHeader
constexpr uint32_t kStreamBundleHeaderBytes = 20; // StreamBundleHeader
constexpr uint32_t kStreamEntryBytes = 12;        // StreamBundleEntry

bool IsCaff(std::span<const uint8_t> data)
{
    return data.size() >= 4 && std::memcmp(data.data(), "CAFF", 4) == 0;
}

std::shared_ptr<const Caff> ParseCaff(std::vector<uint8_t> data, std::string* why)
{
    auto caff = std::make_shared<Caff>();
    if (!caff->Parse(std::move(data), why))
        return nullptr;
    return caff;
}
} // namespace

std::span<const uint8_t> SourceAsset::Part(std::string_view section) const
{
    if (!caff)
        return section == ".data" ? std::span<const uint8_t>(raw) : std::span<const uint8_t>();
    const Caff::Symbol* const part = caff->Find(symbol, section);
    return part ? caff->SymbolBytes(*part) : std::span<const uint8_t>();
}

std::span<const uint8_t> SourceAsset::Region(uint32_t region) const
{
    if (!caff)
        return region ? std::span<const uint8_t>() : std::span<const uint8_t>(raw);
    return region ? caff->SectionBytes(region) : caff->SymbolBytes(*data);
}

bool SourceAsset::Pointer(uint32_t region, uint32_t offset, Target* out) const
{
    if (!caff || !caff->Pointer(region ? region : data->section, region ? offset : data->at + offset, out))
        return false;
    if (out->region == data->section && out->offset >= data->at && out->offset < data->at + data->size)
        *out = {0, out->offset - data->at};
    return true;
}

SourceAsset::Place SourceAsset::PlaceOf(const Caff::Symbol& part) const
{
    const std::string_view section = caff->Sections()[part.section - 1].name;
    if (&part == data)
        return {section, 0, 0, part.size};
    return {section, part.section, part.at, part.size};
}

std::vector<SourceAsset::Place> SourceAsset::Parts() const
{
    std::vector<Place> out;
    if (caff)
    {
        for (const Caff::Symbol* const part : caff->Parts(symbol))
            out.push_back(PlaceOf(*part));
    }
    return out;
}

bool SourceAsset::SymbolAt(Target target, Place* out) const
{
    if (!caff)
        return false;
    const Caff::Symbol* const found = target.region ? caff->SymbolAt(target.region, target.offset) : data;
    if (found)
        *out = PlaceOf(*found);
    return found != nullptr;
}

std::vector<uint32_t> SourceAsset::Pointers(const Place& place) const
{
    if (!caff)
        return {};
    if (place.region)
        return caff->Pointers(place.region, place.offset, place.size);
    std::vector<uint32_t> out = caff->Pointers(data->section, data->at + place.offset, place.size);
    for (uint32_t& at : out)
        at -= data->at;
    return out;
}

bool SourceFile::Open(const std::filesystem::path& path, uint32_t id, std::string_view container, std::string* why)
{
    fileId = id;
    fileContainer = container;
    return file.Open(path, why) && ReadEntries(why);
}

bool SourceFile::Open(std::vector<uint8_t> bytes, uint32_t id, std::string* why)
{
    fileId = id;
    return file.Open(std::move(bytes), why) && ReadEntries(why);
}

bool SourceFile::ReadEntries(std::string* why)
{
    const uint32_t type = AssetId_GetType(fileId);
    isBundle = type == AssetType_Bundle || type == AssetType_StreamBundle;
    if (type == AssetType_Bundle)
        return OpenBundle(why);
    if (type == AssetType_StreamBundle)
        return OpenStreamBundle(why);
    if (file.Size() > UINT32_MAX)
    {
        *why = "too large for an asset";
        return false;
    }
    entries.push_back({fileId, 0, 0, static_cast<uint32_t>(file.Size())});
    return true;
}

// The last symbol is the BundleHeader (0x82290508).
bool SourceFile::OpenBundle(std::string* why)
{
    std::vector<uint8_t> data;
    if (!file.Read(0, file.Size(), &data))
    {
        *why = "can't be read";
        return false;
    }
    caff = ParseCaff(std::move(data), why);
    if (!caff)
        return false;

    *why = "a damaged bundle header";
    if (caff->Symbols().empty() || caff->Symbols().back().size < kBundleHeaderBytes)
        return false;
    const Caff::Symbol& symbol = caff->Symbols().back();
    const auto header = caff->SymbolBytes(symbol);
    version = BigF32(&header[0]);
    revision = BigU32(&header[4]);
    const uint64_t entryCount = BigU32(&header[12]);
    const uint64_t dependencyCount = BigU32(&header[20]);

    const auto array = [&](uint32_t slot, uint64_t bytes, std::span<const uint8_t>* out) {
        assets::RecordSource::Target target;
        if (!bytes)
            return true;
        if (!caff->Pointer(symbol.section, symbol.at + slot, &target))
            return false;
        const auto section = caff->SectionBytes(target.region);
        if (bytes > section.size() - target.offset)
            return false;
        *out = section.subspan(target.offset, bytes);
        return true;
    };
    std::span<const uint8_t> words;
    if (!array(8, entryCount * 8, &words))
        return false;
    for (uint64_t i = 0; i < entryCount; ++i)
        entries.push_back({BigU32(&words[i * 8]), caff->EntrySymbolId(BigU32(&words[i * 8 + 4])), 0, 0});
    if (!array(16, dependencyCount * 4, &words))
        return false;
    for (uint64_t i = 0; i < dependencyCount; ++i)
        dependencies.push_back(BigU32(&words[i * 4]));
    why->clear();
    return true;
}

bool SourceFile::OpenStreamBundle(std::string* why)
{
    *why = "a damaged stream bundle header";
    std::vector<uint8_t> header;
    if (!file.Read(0, kStreamBundleHeaderBytes, &header) || BigU32(&header[4]) != kStreamEntryBytes)
        return false;
    version = BigF32(&header[0]);
    const uint64_t entryCount = BigU32(&header[8]);
    revision = BigU32(&header[12]);
    const uint64_t dependencyCount = BigU32(&header[16]);

    std::vector<uint8_t> table;
    const uint64_t entriesAt = dependencyCount * 4;
    if (!file.Read(kStreamBundleHeaderBytes, entriesAt + entryCount * kStreamEntryBytes, &table))
        return false;
    for (uint64_t i = 0; i < dependencyCount; ++i)
        dependencies.push_back(BigU32(&table[i * 4]));
    for (uint64_t i = 0; i < entryCount; ++i)
    {
        const uint8_t* const entry = &table[entriesAt + i * kStreamEntryBytes];
        if (BigU32(entry)) // one bundle has an empty entry without an id
            entries.push_back({BigU32(entry), 0, BigU32(entry + 4), BigU32(entry + 8)});
    }
    why->clear();
    return true;
}

std::string SourceFile::ContainerOf(const Entry& entry) const
{
    if (AssetId_GetType(entry.id) != AssetType_LocText)
        return {};
    return isBundle ? std::format("{:08x}", fileId) : fileContainer;
}

bool SourceFile::Load(const Entry& entry, SourceAsset* out, std::string* why)
{
    out->id = entry.id;
    out->container = ContainerOf(entry);
    out->symbol = entry.symbol;
    out->caff = caff;
    if (!caff)
    {
        std::vector<uint8_t> data;
        if (!file.Read(entry.at, entry.size, &data))
        {
            *why = "cut short";
            return false;
        }
        if (!IsCaff(data))
        {
            out->raw = std::move(data);
            return true;
        }
        out->caff = ParseCaff(std::move(data), why);
        if (!out->caff)
            return false;
        if (out->caff->Symbols().empty())
        {
            *why = "a Caff without symbols";
            return false;
        }
        out->symbol = out->caff->Symbols().front().id;
    }
    out->data = out->caff->Find(out->symbol, ".data");
    if (!out->data)
        *why = "no .data in its Caff";
    return out->data != nullptr;
}
} // namespace install
