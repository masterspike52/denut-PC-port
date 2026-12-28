#include "install/install.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>

#include "assets/content_index.h"
#include "assets/json.h"
#include "assets/pack.h"
#include "core/asset_id.h"
#include "install/asset_names.h"
#include "install/converter.h"
#include "install/extract.h"
#include "install/live_package.h"
#include "install/pack_writer.h"
#include "install/source_file.h"

namespace install
{
namespace
{
namespace fs = std::filesystem;

constexpr uint32_t kBundleVersion = 1; // of the bundles' own json

constexpr size_t kMaxPackageName = 40;   // the game keeps 41 characters and a null
constexpr uint32_t kAchievementCount = 60;
constexpr unsigned kMaxDefaultJobs = 4;
constexpr std::string_view kUnfinishedFile = "unfinished"; // in the content folder until its first conversion is done
constexpr uint64_t kContentBytes = uint64_t{6} << 30; // what the converted files and the pack take, with some to spare

struct InputFile
{
    fs::path path;
    std::string name; // from the folder holding assets, update and dlc, for index.csv
    uint32_t id = 0;
    std::string container;
    uint64_t size = 0;
    std::string stamp;
    std::shared_ptr<LivePackage> package; // the one it's inside of, where path is its name there
};

std::string TypeName(uint32_t id)
{
    const uint32_t type = AssetId_GetType(id);
    return type < AssetType_Count ? AssetType_Get(type)->name : std::format("type{}", type);
}

std::string HexId(uint32_t id)
{
    return std::format("{:08x}", id);
}

// The id a file is named after: its last 8 hex digits, which folders may split; 0 when it has none.
uint32_t IdOf(const fs::path& relative)
{
    std::string digits;
    for (auto it = relative.end(); it != relative.begin() && digits.size() < 8;)
        digits = (--it)->string() + digits;
    uint32_t id = 0;
    const char* const end = digits.data() + digits.size();
    const auto result = std::from_chars(digits.data(), end, id, 16);
    return digits.size() == 8 && result.ec == std::errc() && result.ptr == end ? id : 0;
}

// Text for one language is <game>/loctext/<language>/<id>.
std::string ContainerOf(const fs::path& relative)
{
    const fs::path language = relative.parent_path();
    return language.parent_path() == "loctext" ? language.filename().string() : std::string();
}

void FindFiles(const fs::path& folder, std::string_view label, std::vector<InputFile>* out)
{
    for (const auto& entry : fs::recursive_directory_iterator(folder))
    {
        if (!entry.is_regular_file())
            continue;
        const fs::path relative = entry.path().lexically_relative(folder);
        InputFile file;
        file.id = IdOf(relative);
        if (!file.id)
            continue;
        file.path = entry.path();
        file.name = std::format("{}/{}", label, relative.generic_string());
        file.container = ContainerOf(relative);
        file.size = entry.file_size();
        file.stamp = std::format("{}-{}", file.size, entry.last_write_time().time_since_epoch().count());
        out->push_back(std::move(file));
    }
}

// The lists of assets among the game's files, which are text and spell their names out.
void ReadNames(const fs::path& folder, AssetNames* names)
{
    for (const auto& entry : fs::recursive_directory_iterator(folder))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".txt")
            continue;
        std::vector<uint8_t> bytes(static_cast<size_t>(entry.file_size()));
        std::ifstream stream(entry.path(), std::ios::binary);
        if (stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
            names->ReadText(bytes);
    }
}

// Written beside its place and then moved, so a file that exists is whole.
bool WriteWhole(const fs::path& path, const void* data, size_t size)
{
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    fs::path part = path;
    part += ".part";
    {
        std::ofstream stream(part, std::ios::binary | std::ios::trunc);
        stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        stream.close();
        if (!stream)
            return false;
    }
    fs::rename(part, path, error);
    return !error;
}

// The files the game still opens by path: the lists of loose assets and fonts, which are text, and the font
// library's own font files.
void CopyPlainFiles(const fs::path& from, const fs::path& to)
{
    if (!fs::is_directory(from))
        return;
    for (const auto& entry : fs::recursive_directory_iterator(from))
    {
        const fs::path extension = entry.path().extension();
        if (!entry.is_regular_file() || (extension != ".txt" && extension != ".ini" && extension != ".sbp"))
            continue;
        const fs::path target = to / entry.path().lexically_relative(from);
        fs::create_directories(target.parent_path());
        fs::copy_file(entry.path(), target, fs::copy_options::update_existing);
    }
}

// A folder name that src/xam/content.cpp takes as a package's.
std::string PackageName(const fs::path& path)
{
    std::string name = path.filename().string().substr(0, kMaxPackageName);
    for (char& c : name)
    {
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z'))
            c = '_';
    }
    return name;
}

// What the game opens of a package itself: its list of assets under content/dlc, and the achievements' pictures.
bool WritePackage(LivePackage& package, const std::string& name, const fs::path& out, std::string* why)
{
    const LivePackage::File* const list = package.Find("index.txt");
    std::vector<uint8_t> bytes;
    if (!list || !package.Read(*list, &bytes) || bytes.empty())
    {
        *why = "no index.txt that can be read";
        return false;
    }
    const fs::path folder = out / "dlc" / name;
    *why = "can't be written";
    if (!WriteWhole(folder / "files" / "index.txt", bytes.data(), bytes.size()))
        return false;
    const std::vector<uint8_t>& thumbnail = package.Thumbnail();
    if (!thumbnail.empty() && !WriteWhole(folder / "thumbnail.png", thumbnail.data(), thumbnail.size()))
        return false;

    const LivePackage::File* const configuration = package.Find("spa.bin");
    if (configuration && package.Read(*configuration, &bytes))
    {
        for (uint32_t id = 1; id <= kAchievementCount; ++id)
        {
            const std::vector<uint8_t> image = ConfigurationImage(bytes, id);
            if (!image.empty() &&
                !WriteWhole(out / "achievements" / std::format("{}.png", id), image.data(), image.size()))
                return false;
        }
    }

    // Last, as the game takes a folder with one for a whole package.
    assets::Json info = assets::Json::Object();
    info.Set("displayName", assets::Json::String(package.DisplayName()));
    info.Set("type", assets::Json::Unsigned(package.ContentType()));
    const std::string text = info.Dump();
    if (!WriteWhole(folder / "package.json", text.data(), text.size()))
        return false;
    why->clear();
    return true;
}

class Installer
{
public:
    Installer(const Options& options_, Monitor& monitor_)
        : options(options_), monitor(monitor_), fingerprint(ConverterFingerprint())
    {
    }

    bool Run(std::string* why)
    {
        monitor.Begin(Step::Convert, 0);
        FindFiles(options.game, "assets", &files);
        ReadNames(options.game, &names);
        if (fs::is_directory(options.update))
        {
            FindFiles(options.update, "update", &files);
            ReadNames(options.update, &names);
        }
        if (fs::is_directory(options.dlc))
            FindPackages();
        uint64_t total = 0;
        for (const InputFile& file : files)
        {
            stamps[file.name] = file.stamp;
            total += file.size;
        }
        monitor.Begin(Step::Convert, total);
        std::stable_sort(files.begin(), files.end(),
                         [](const InputFile& a, const InputFile& b) { return a.size > b.size; });

        if (!index.Load(options.out / assets::kIndexFile))
            WriteWhole(options.out / kUnfinishedFile, "", 0);
        for (const assets::ContentRow& row : index.Rows())
        {
            if (assets::AssetStem(row) != HexId(row.id))
                names.Add(row.type, assets::AssetStem(row));
        }
        if (!WriteIndex())
        {
            *why = std::format("can't write {}", options.out.string());
            return false;
        }
        CopyPlainFiles(options.game, options.out);
        CopyPlainFiles(options.update, options.out / "update");
        journal.open(options.out / assets::kIndexFile, std::ios::binary | std::ios::app);
        NameFiles();

        std::vector<std::thread> workers;
        for (unsigned i = 0; i < std::max(1u, options.jobs); ++i)
            workers.emplace_back([this] { Work(); });
        for (std::thread& worker : workers)
            worker.join();
        NameFiles(); // models name textures that may have been written before them
        journal.close();
        if (!monitor.IsStopping())
            WritePackages();

        const bool wrote = WriteIndex();
        if (!wrote)
            *why = "can't write the index";
        std::printf("%u assets converted, %u failed\n", converted.load(), failed.load());
        for (const auto& [type, count] : unconverted)
            std::printf("%u %s assets left out: nothing converts them yet\n", count, type.c_str());
        const bool isDone = wrote && !monitor.IsStopping();
        std::error_code error;
        if (isDone && options.only.empty())
            fs::remove(options.out / kUnfinishedFile, error);
        return isDone;
    }

private:
    // The game's packages in the dlc folder; their assets are converted with all the others.
    void FindPackages()
    {
        for (const auto& entry : fs::directory_iterator(options.dlc))
        {
            if (!entry.is_regular_file())
                continue;
            auto package = std::make_shared<LivePackage>();
            std::string why;
            if (!OpenDlc(entry.path(), package.get(), &why))
            {
                std::fprintf(stderr, "%s left out: %s\n", entry.path().string().c_str(), why.c_str());
                continue;
            }
            const std::string name = PackageName(entry.path());
            const auto time = entry.last_write_time().time_since_epoch().count();
            for (const LivePackage::File& inside : package->Files())
            {
                InputFile file;
                file.id = IdOf(inside.name);
                if (!file.id)
                    continue;
                file.path = inside.name;
                file.name = std::format("dlc/{}/{}", name, inside.name);
                file.size = inside.size;
                file.stamp = std::format("{}-{}", file.size, time);
                file.package = package;
                files.push_back(std::move(file));
            }
            std::vector<uint8_t> list;
            const LivePackage::File* const listed = package->Find("index.txt");
            if (listed && package->Read(*listed, &list))
                names.ReadText(list);
            packages.emplace_back(name, std::move(package));
        }
    }

    // <type>/[<container>/]<name><extension>. An asset or a bundle whose name isn't known has its id in hex there.
    std::string FileOf(const assets::ContentRow& row, std::string_view extension) const
    {
        std::string name = names.Find(row.id);
        if (name.empty())
            name = HexId(row.id);
        if (row.container.empty())
            return std::format("{}/{}{}", row.type, name, extension);

        const uint32_t bundle = IdOf(row.container); // 0 for a language
        const std::string folder = bundle ? names.Find(bundle) : std::string();
        return std::format("{}/{}/{}{}", row.type, folder.empty() ? row.container : folder, name, extension);
    }

    // Moves the files that were written before their names were known. No other thread may be running.
    void NameFiles()
    {
        std::map<fs::path, std::multimap<std::string, fs::path>> folders; // their files, by the name up to its '.'
        const std::vector<assets::ContentRow> rows = index.Rows();
        for (assets::ContentRow row : rows)
        {
            const std::string stem(assets::AssetStem(row));
            const fs::path from = options.out / row.file;
            const std::string file = FileOf(row, from.filename().string().substr(stem.size()));
            std::error_code error;
            if (file == row.file || !fs::exists(from, error))
                continue;

            const auto [folder, isNew] = folders.try_emplace(from.parent_path());
            if (isNew)
            {
                for (const auto& entry : fs::directory_iterator(folder->first))
                {
                    const std::string name = entry.path().filename().string();
                    folder->second.emplace(name.substr(0, name.find('.')), entry.path());
                }
            }

            // The main file goes first: if this is stopped halfway, the row's file is missing and gets converted again.
            row.file = file;
            const fs::path to = options.out / file;
            fs::create_directories(to.parent_path());
            fs::rename(from, to);
            const std::string name(assets::AssetStem(row));
            const auto [first, last] = folder->second.equal_range(stem);
            for (auto it = first; it != last; ++it)
            {
                if (it->second == from)
                    continue;
                const fs::path target = to.parent_path() / (name + it->second.filename().string().substr(stem.size()));
                if (fs::is_directory(target))
                    fs::remove_all(target); // left by an earlier run that was stopped here
                fs::rename(it->second, target);
            }
            Record(std::move(row));
        }
    }

    // After their assets, so that the game doesn't see a package before what it lists is there.
    void WritePackages()
    {
        for (const auto& [name, package] : packages)
        {
            std::string why;
            if (WritePackage(*package, name, options.out, &why))
                continue;
            ++failed;
            monitor.Report(std::format("dlc/{}: {}", name, why));
        }
    }

    bool OpenSource(const InputFile& file, SourceFile* source, std::string* why)
    {
        if (!file.package)
            return source->Open(file.path, file.id, file.container, why);
        const LivePackage::File* const inside = file.package->Find(file.path.string());
        std::vector<uint8_t> bytes;
        if (!inside || !file.package->Read(*inside, &bytes))
        {
            *why = "can't be read";
            return false;
        }
        return source->Open(std::move(bytes), file.id, why);
    }

    void Work()
    {
        for (size_t i = next++; i < files.size() && !monitor.IsStopping(); i = next++)
        {
            uint64_t counted = 0; // of the file's bytes, in the monitor
            // An exception here is a bad allocation or a full disk's stream; the file is tried again next time.
            try
            {
                Convert(files[i], &counted);
            }
            catch (const std::exception& problem)
            {
                Fail(files[i], files[i].id, problem.what());
            }
            monitor.Add(files[i].size - counted);
        }
    }

    bool Listed(const std::vector<std::string>& types, std::string_view type) const
    {
        return std::find(types.begin(), types.end(), type) != types.end();
    }

    std::optional<assets::ContentRow> Installed(uint32_t id, const std::string& container)
    {
        std::lock_guard guard(lock);
        const assets::ContentRow* const row = index.Find(id, container);
        if (!row || row->container != container)
            return std::nullopt;
        return *row;
    }

    // Whether the asset is as this version makes it, from a file that hasn't changed.
    bool IsCurrent(uint32_t id, const std::string& container, uint32_t version)
    {
        const auto row = Installed(id, container);
        if (!row || row->version != version)
            return false;
        const auto stamp = stamps.find(row->source);
        return stamp != stamps.end() && stamp->second == row->stamp && fs::exists(options.out / row->file);
    }

    // A bundle's row is written once all its assets are, and holds the converters' fingerprint as well.
    std::string BundleStamp(const InputFile& file) const { return std::format("{}-{:08x}", file.stamp, fingerprint); }

    void Convert(const InputFile& file, uint64_t* counted)
    {
        const uint32_t type = AssetId_GetType(file.id);
        if (type == AssetType_Bundle || type == AssetType_StreamBundle)
        {
            const auto row = Installed(file.id, {});
            if (options.redo.empty() && row && row->version == kBundleVersion && row->stamp == BundleStamp(file) &&
                fs::exists(options.out / row->file))
                return;
        }
        else if (const Converter* converter = FindConverter(TypeName(file.id)))
        {
            if (!Wanted(file.id, file.container, *converter))
                return;
        }

        SourceFile source;
        std::string why;
        monitor.SetFile(file.name);
        if (!OpenSource(file, &source, &why))
        {
            Fail(file, file.id, why);
            return;
        }

        bool complete = options.only.empty();
        const uint64_t share = file.size / std::max<size_t>(1, source.Entries().size());
        for (const SourceFile::Entry& entry : source.Entries())
        {
            if (monitor.IsStopping())
                return;
            complete &= ConvertAsset(file, source, entry);
            monitor.Add(share);
            *counted += share;
        }
        if (source.IsBundle() && complete && !WriteBundle(file, source))
            Fail(file, file.id, "can't be written");
    }

    bool Wanted(uint32_t id, const std::string& container, const Converter& converter)
    {
        if (!options.only.empty() && !Listed(options.only, converter.type))
            return false;
        return Listed(options.redo, converter.type) || !IsCurrent(id, container, converter.version);
    }

    // False when it failed. Bundles share assets, and the first to reach one converts it.
    bool ConvertAsset(const InputFile& file, SourceFile& source, const SourceFile::Entry& entry)
    {
        const std::string container = source.ContainerOf(entry);
        {
            std::lock_guard guard(lock);
            if (!claimed.insert(std::format("{:08x}{}", entry.id, container)).second)
                return true;
        }

        const std::string type = TypeName(entry.id);
        const Converter* const converter = FindConverter(type);
        if (!converter)
        {
            std::lock_guard guard(lock);
            ++unconverted[type];
            return true;
        }
        if (!Wanted(entry.id, container, *converter))
            return true;

        SourceAsset asset;
        std::vector<Output> outputs;
        std::string why;
        if (!source.Load(entry, &asset, &why) || !converter->convert(asset, &outputs, &why))
        {
            Fail(file, entry.id, why);
            return false;
        }
        names.ReadAsset(asset);

        assets::ContentRow row;
        row.id = entry.id;
        row.type = type;
        row.container = container;
        row.version = converter->version;
        row.source = file.name;
        row.stamp = file.stamp;
        // Another thread may learn the name meanwhile, and one that's already there is moved with its companions later.
        const auto old = Installed(entry.id, container);
        row.file = old ? old->file : FileOf(row, {});
        row.file = assets::CompanionFile(row, outputs.front().extension);
        // The main file goes last, so its companions exist whenever it does.
        for (size_t i = outputs.size(); i-- > 0;)
        {
            const fs::path path = options.out / assets::CompanionFile(row, outputs[i].extension);
            if (!WriteWhole(path, outputs[i].bytes.data(), outputs[i].bytes.size()))
            {
                Fail(file, entry.id, "can't be written");
                return false;
            }
        }
        Record(std::move(row));
        ++converted;
        return true;
    }

    bool WriteBundle(const InputFile& file, const SourceFile& source)
    {
        assets::Json bundle = assets::Json::Object();
        bundle.Set("asset", assets::Json::String(std::format("0x{:08x}", file.id)));
        bundle.Set("type", assets::Json::String(TypeName(file.id)));
        bundle.Set("version", assets::Json::Float(source.Version()));
        bundle.Set("revision", assets::Json::Unsigned(source.Revision()));
        assets::Json& dependencies = bundle.Set("dependencies", assets::Json::Array());
        for (const uint32_t id : source.Dependencies())
            dependencies.Add(assets::Json::String(std::format("0x{:08x}", id)));
        assets::Json& entries = bundle.Set("assets", assets::Json::Array());
        for (const SourceFile::Entry& entry : source.Entries())
            entries.Add(assets::Json::String(std::format("0x{:08x}", entry.id)));

        assets::ContentRow row;
        row.id = file.id;
        row.type = TypeName(file.id);
        row.version = kBundleVersion;
        row.source = file.name;
        row.stamp = BundleStamp(file);
        row.file = FileOf(row, ".json");
        const std::string text = bundle.Dump();
        if (!WriteWhole(options.out / row.file, text.data(), text.size()))
            return false;
        Record(std::move(row));
        return true;
    }

    // Appended to the index at once, so a run that's stopped is carried on by the next.
    void Record(assets::ContentRow row)
    {
        std::lock_guard guard(lock);
        journal << assets::FormatRow(row) << std::flush;
        index.Add(std::move(row));
    }

    bool WriteIndex()
    {
        std::vector<assets::ContentRow> rows = index.Rows();
        std::sort(rows.begin(), rows.end(), [](const assets::ContentRow& a, const assets::ContentRow& b) {
            return a.id != b.id ? a.id < b.id : a.container < b.container;
        });
        std::string text(assets::IndexHeader());
        for (const assets::ContentRow& row : rows)
            text += assets::FormatRow(row);
        return WriteWhole(options.out / assets::kIndexFile, text.data(), text.size());
    }

    void Fail(const InputFile& file, uint32_t id, std::string_view why)
    {
        ++failed;
        monitor.Report(std::format("{}: {} {:08x}: {}", file.name, TypeName(id), id, why));
    }

    const Options& options;
    Monitor& monitor;
    const uint32_t fingerprint;
    AssetNames names;
    std::vector<InputFile> files;
    std::vector<std::pair<std::string, std::shared_ptr<LivePackage>>> packages; // by their folder's name
    std::unordered_map<std::string, std::string> stamps; // by file name
    std::atomic<size_t> next = 0;
    std::atomic<uint32_t> converted = 0;
    std::atomic<uint32_t> failed = 0;

    std::mutex lock; // of the rest
    assets::ContentIndex index;
    std::ofstream journal;
    std::set<std::string> claimed;
    std::map<std::string, uint32_t> unconverted;
};
} // namespace

unsigned DefaultJobs()
{
    return std::clamp(std::thread::hardware_concurrency(), 1u, kMaxDefaultJobs);
}

bool Extract(const Options& options, Monitor& monitor, std::string* why)
{
    std::error_code error;
    const uint64_t roomToLeave = fs::exists(options.out / assets::kIndexFile, error) ? 0 : kContentBytes;
    if (!options.disc.empty() && !ExtractDisc(options.disc, options.game, roomToLeave, monitor, why))
        return false;
    if (!options.titleUpdate.empty() && !ExtractTitleUpdate(options.titleUpdate, options.update, monitor, why))
        return false;
    return std::all_of(options.packages.begin(), options.packages.end(),
                       [&](const fs::path& package) { return AddDlc(package, options.dlc, monitor, why); });
}

bool Convert(const Options& options, Monitor& monitor, std::string* why)
{
    return Installer(options, monitor).Run(why);
}

bool Pack(const Options& options, Monitor& monitor, std::string* why)
{
    return options.pack ? WritePacks(options, monitor, why) : RemovePacks(options.out, why);
}

bool IsConverted(const fs::path& content)
{
    std::error_code error;
    return fs::exists(content / assets::kIndexFile, error) && !fs::exists(content / kUnfinishedFile, error);
}

bool HasPacks(const fs::path& content)
{
    std::error_code error;
    return fs::exists(content / assets::kPackFolder / assets::kPackIndex, error);
}

int Install(const Options& options)
{
    Monitor monitor;
    std::string why;
    try
    {
        if (options.onlyPack && !IsConverted(options.out))
            why = "nothing is installed that could be packed";
        const bool isReady =
            options.onlyPack ? why.empty() : (Extract(options, monitor, &why) && Convert(options, monitor, &why));
        if (isReady && Pack(options, monitor, &why))
            return monitor.Problems() ? 1 : 0;
    }
    catch (const std::exception& problem)
    {
        why = problem.what();
    }
    std::fprintf(stderr, "%s\n", why.c_str());
    return 1;
}
} // namespace install
