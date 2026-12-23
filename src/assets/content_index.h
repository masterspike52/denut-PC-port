#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace assets
{
constexpr std::string_view kIndexFile = "index.csv";

// One installed asset, a line of content/index.csv. A bundle is one too: its file lists what it holds.
struct ContentRow
{
    uint32_t id = 0;
    std::string type;
    std::string container; // the bundle or language folder it's from, when others hold another version of it
    std::string file;      // from the content folder, '/' separated; its companions are named after it
    uint32_t version = 0;  // of the converter that made it
    std::string source;    // the game file it was read from
    std::string stamp;     // that file's size and time, so an unchanged file isn't converted again
};

std::string FormatRow(const ContentRow& row); // with its line end
bool ParseRow(std::string_view line, ContentRow* out);
std::string_view IndexHeader();

std::string_view AssetStem(const ContentRow& row); // the asset's name in the row's file, or its id in hex when unknown
std::string CompanionFile(const ContentRow& row, std::string_view extension); // the row's file with another extension

class ContentIndex
{
public:
    // Adds a file's rows, later ones over earlier; false when it can't be read. A cut short last line is skipped.
    bool Load(const std::filesystem::path& file);
    void Add(ContentRow row);

    // The container's own version of the asset, else the one all share.
    const ContentRow* Find(uint32_t id, std::string_view container) const;
    const std::vector<ContentRow>& Rows() const { return rows; }

private:
    std::vector<ContentRow> rows;
    std::unordered_map<std::string, size_t> byKey;
};
} // namespace assets
