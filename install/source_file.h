#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "assets/codec.h"
#include "install/caff.h"
#include "install/game_file.h"

namespace install
{
// One asset as the game's files hold it: a symbol of a Caff, or bytes of its own (wave banks and movies).
class SourceAsset : public assets::RecordSource
{
public:
    uint32_t Id() const { return id; }
    const std::string& Container() const { return container; } // assets::ContentRow::container
    std::span<const uint8_t> Part(std::string_view section) const; // ".data" gives a raw asset's bytes

    // Region 0 is the asset's own .data, and region n the n-th section of its Caff.
    std::span<const uint8_t> Region(uint32_t region) const override;
    bool Pointer(uint32_t region, uint32_t offset, Target* out) const override;

    // For a type with more parts than .data, or with pointers to other symbols. None of these work for a raw asset.
    struct Place
    {
        std::string_view section; // its name
        uint32_t region;
        uint32_t offset;
        uint32_t size;
    };
    std::vector<Place> Parts() const;
    bool SymbolAt(Target target, Place* out) const;           // the symbol that a place is in
    std::vector<uint32_t> Pointers(const Place& place) const; // the offsets of its pointers in the region

private:
    friend class SourceFile;

    Place PlaceOf(const Caff::Symbol& part) const;

    uint32_t id = 0;
    std::string container;
    std::shared_ptr<const Caff> caff; // null when raw
    uint32_t symbol = 0;
    const Caff::Symbol* data = nullptr;
    std::vector<uint8_t> raw;
};

// A game file named after an asset id: a bundle, a stream bundle, or a single asset.
class SourceFile
{
public:
    struct Entry
    {
        uint32_t id;
        uint32_t symbol; // in a bundle
        uint32_t at;     // in a stream bundle
        uint32_t size;
    };

    // The container is the language a single text asset is for.
    bool Open(const std::filesystem::path& path, uint32_t id, std::string_view container, std::string* why);
    bool Open(std::vector<uint8_t> bytes, uint32_t id, std::string* why); // one from a downloaded package

    bool IsBundle() const { return isBundle; } // of either kind
    float Version() const { return version; }
    uint32_t Revision() const { return revision; }
    const std::vector<uint32_t>& Dependencies() const { return dependencies; }
    const std::vector<Entry>& Entries() const { return entries; }

    // The entry's container, which only text has: its strings differ between bundles and languages.
    std::string ContainerOf(const Entry& entry) const;
    bool Load(const Entry& entry, SourceAsset* out, std::string* why);

private:
    bool ReadEntries(std::string* why);
    bool OpenBundle(std::string* why);
    bool OpenStreamBundle(std::string* why);

    GameFile file;
    uint32_t fileId = 0;
    std::string fileContainer;
    bool isBundle = false;
    std::shared_ptr<const Caff> caff; // a bundle's
    float version = 0.0f;
    uint32_t revision = 0;
    std::vector<uint32_t> dependencies;
    std::vector<Entry> entries;
};
} // namespace install
