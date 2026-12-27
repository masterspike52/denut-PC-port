#include "assets/content_index.h"

#include <charconv>
#include <format>
#include <fstream>

namespace assets
{
namespace
{
constexpr std::string_view kHeader = "id,type,container,file,version,source,stamp\n";
constexpr size_t kColumns = 7;

std::string KeyOf(uint32_t id, std::string_view container)
{
    return std::format("{:08x}{}", id, container);
}

template <typename T>
bool ParseNumber(std::string_view text, T* out, int base)
{
    const char* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, *out, base);
    return !text.empty() && result.ec == std::errc() && result.ptr == end;
}
} // namespace

std::string_view IndexHeader()
{
    return kHeader;
}

// No field holds a comma or a quote: they're ids, type names and the game's own file names.
std::string FormatRow(const ContentRow& row)
{
    return std::format("{:08x},{},{},{},{},{},{}\n", row.id, row.type, row.container, row.file, row.version, row.source,
                       row.stamp);
}

bool ParseRow(std::string_view line, ContentRow* out)
{
    std::string_view fields[kColumns];
    for (size_t i = 0; i < kColumns; ++i)
    {
        const size_t end = line.find(',');
        if ((end == std::string_view::npos) != (i == kColumns - 1))
            return false;
        fields[i] = line.substr(0, end);
        line.remove_prefix(i == kColumns - 1 ? line.size() : end + 1);
    }
    out->type = fields[1];
    out->container = fields[2];
    out->file = fields[3];
    out->source = fields[5];
    out->stamp = fields[6];
    return ParseNumber(fields[0], &out->id, 16) && ParseNumber(fields[4], &out->version, 10);
}

std::string_view AssetStem(const ContentRow& row)
{
    std::string_view stem = row.file;
    stem.remove_prefix(stem.rfind('/') + 1); // npos + 1 is 0
    return stem.substr(0, stem.find('.'));
}

std::string CompanionFile(const ContentRow& row, std::string_view extension)
{
    const std::string_view stem = AssetStem(row);
    const size_t end = static_cast<size_t>(stem.data() - row.file.data()) + stem.size();
    return row.file.substr(0, end).append(extension);
}

bool ContentIndex::Load(const std::filesystem::path& file)
{
    std::ifstream stream(file, std::ios::binary);
    if (!stream)
        return false;
    // All at once, as a hard disk has other things to read at the same time.
    std::string text(static_cast<size_t>(stream.seekg(0, std::ios::end).tellg()), '\0');
    if (!stream.seekg(0).read(text.data(), static_cast<std::streamsize>(text.size())))
        return false;
    std::string_view left = text;
    for (size_t end; (end = left.find('\n')) != std::string_view::npos; left.remove_prefix(end + 1))
    {
        std::string_view line = left.substr(0, end);
        ContentRow row;
        if (ParseRow(line, &row)) // the header isn't a row, and a whole line ends in '\n'
            Add(std::move(row));
    }
    return true;
}

void ContentIndex::Add(ContentRow row)
{
    const auto [it, added] = byKey.try_emplace(KeyOf(row.id, row.container), rows.size());
    if (added)
        rows.push_back(std::move(row));
    else
        rows[it->second] = std::move(row);
}

const ContentRow* ContentIndex::Find(uint32_t id, std::string_view container) const
{
    auto it = container.empty() ? byKey.end() : byKey.find(KeyOf(id, container));
    if (it == byKey.end())
        it = byKey.find(KeyOf(id, {}));
    return it == byKey.end() ? nullptr : &rows[it->second];
}
} // namespace assets
