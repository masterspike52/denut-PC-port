#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "assets/json.h"
#include "compiler.h"
#include "render/material.h"

// Compiles model.hlsl once for every structure that the materials of the installed models have, while the game is built:
//   denut_materials <model.hlsl> <the content folder> <what to write, for the exe to have as a resource>
//       [<the Vulkan SDK's dxcompiler library> <a file with what to tell it, a word a line>], for Vulkan
namespace
{
using assets::Json;
using materials::Bytes;
using materials::Compiler;
using materials::Macro;
using render::MaterialStructure;

constexpr const char* kGeneralShader = "model";
constexpr const char* kVariants[] = {nullptr, "ALPHA_TEST"};

// The bundles in the order that the game comes to them, which is the order the versions get. The others come after these.
constexpr const char* kBundles[] = {
    "banjox_ui_frontend_startscreen", "banjox_ui_frontend_main",      "banjox_ui_frontend_houseinterior",
    "banjox_spiralmountain_startofgame", "banjox_spiralmountain_common", "banjox_showdowntown_common",
    "banjox_showdowntown_morning",    "banjox_showdowntown_carpark",  "banjox_nuttyacres_common",
    "banjox_nuttyacres_act1_main",    "banjox_banjoland_common",      "banjox_cpu_common",
    "banjox_worldofsport_common",     "banjox_terrorium_common"};
constexpr uint32_t kFirstBundles = 3; // the title's and the menu's

struct Version
{
    MaterialStructure structure;
    uint32_t bundle; // the first in kBundles that has it, or how many those are
    Bytes code[std::size(kVariants)];
};

// data/materials.bin, which takes the content folder's place where there is none. It has to be written again whenever
// render::StructureOf changes: denut_materials --list <the content folder> <what to write>
constexpr uint32_t kListMagic = 0x314C544D; // "MTL1"

struct ListHeader
{
    uint32_t magic;
    uint32_t entryBytes;
    uint32_t count;
};

struct ListEntry
{
    MaterialStructure structure;
    uint32_t bundle;
};

struct ModelMaterials
{
    std::string asset; // its id, as the bundles write it
    std::vector<MaterialStructure> structures;
};

uint32_t WordAt(const Bytes& bytes, size_t at)
{
    uint32_t word = 0;
    if (at + sizeof(word) <= bytes.size())
        std::memcpy(&word, bytes.data() + at, sizeof(word));
    return word;
}

uint64_t NumberOf(const Json* value)
{
    uint64_t number = UINT32_MAX;
    return value && value->GetUnsigned(&number) ? number : UINT32_MAX;
}

bool ReadFile(const std::filesystem::path& path, Bytes* out)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return false;
    out->resize(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(out->size())));
}

bool ParseText(const uint8_t* text, size_t size, Json* out)
{
    std::string why;
    return Json::Parse({reinterpret_cast<const char*>(text), size}, out, &why);
}

// The materials are among the buffer views of the .glb next to the model's .json, which names them.
bool CollectMaterials(const std::filesystem::path& path, ModelMaterials* out)
{
    constexpr size_t kTextAt = 20; // after the file's header and its first chunk's
    constexpr size_t kChunkHeaderBytes = 8;
    Bytes text;
    Json model;
    if (!ReadFile(path, &text) || !ParseText(text.data(), text.size(), &model))
        return false;
    const Json* const asset = model.Find("asset");
    const Json* const shaders = model.Find("shaders");
    if (asset)
        out->asset = asset->Text();
    if (!shaders)
        return true;

    Bytes file;
    Json document;
    const size_t length = ReadFile(std::filesystem::path(path).replace_extension(".glb"), &file) ? WordAt(file, 12) : 0;
    if (!length || kTextAt + length + kChunkHeaderBytes > file.size() || !ParseText(&file[kTextAt], length, &document))
        return false;
    const Json* const views = document.Find("bufferViews");
    const size_t binary = kTextAt + length + kChunkHeaderBytes;
    for (size_t i = 0; i < shaders->Count(); ++i)
    {
        const Json* const name = shaders->At(i).Find("shader");
        const uint64_t index = NumberOf(shaders->At(i).Find("view"));
        if (!name || name->Text() != kGeneralShader)
            continue;
        if (!views || index >= views->Count())
            return false;
        const uint64_t at = binary + NumberOf(views->At(index).Find("byteOffset"));
        render::MaterialData material;
        if (NumberOf(views->At(index).Find("byteLength")) != sizeof(material) || at + sizeof(material) > file.size())
            return false;
        std::memcpy(&material, &file[at], sizeof(material));
        out->structures.push_back(render::StructureOf(material));
    }
    return true;
}

// The first of kBundles that each asset is in, counting those a bundle depends on as part of it.
std::map<std::string, uint32_t> OrderAssets(const std::filesystem::path& content)
{
    std::map<std::string, Json> bundles; // by their ids
    std::map<std::string, std::string> ids;
    std::error_code none;
    for (const auto& entry : std::filesystem::directory_iterator(content / "bundle", none))
    {
        Bytes text;
        Json bundle;
        if (!ReadFile(entry.path(), &text) || !ParseText(text.data(), text.size(), &bundle) || !bundle.Find("asset"))
            continue;
        const std::string id = bundle.Find("asset")->Text();
        ids[entry.path().stem().string()] = id;
        bundles[id] = std::move(bundle);
    }

    std::map<std::string, uint32_t> order;
    for (uint32_t i = 0; i < std::size(kBundles); ++i)
    {
        std::vector<std::string> left = {ids[kBundles[i]]};
        std::set<std::string> seen;
        while (!left.empty())
        {
            const std::string id = std::move(left.back());
            left.pop_back();
            const auto bundle = bundles.find(id);
            if (bundle == bundles.end() || !seen.insert(id).second)
                continue;
            const Json* const assets = bundle->second.Find("assets");
            const Json* const needs = bundle->second.Find("dependencies");
            for (size_t n = 0; assets && n < assets->Count(); ++n)
                order.try_emplace(assets->At(n).Text(), i);
            for (size_t n = 0; needs && n < needs->Count(); ++n)
                left.push_back(needs->At(n).Text());
        }
    }
    return order;
}

// Calls work with each number below count, on every processor but one.
template <typename Work>
void ForEach(size_t count, Work work)
{
    std::atomic<size_t> next{0};
    std::vector<std::thread> threads;
    for (uint32_t i = 0; i < std::max(2u, std::thread::hardware_concurrency()) - 1; ++i)
    {
        threads.emplace_back(
            [&]
            {
                for (size_t at = next++; at < count; at = next++)
                    work(at);
            });
    }
    for (std::thread& thread : threads)
        thread.join();
}

// The structure's words, as material.hlsli takes them.
std::vector<Macro> MacrosOf(const MaterialStructure& structure)
{
    const auto listOf = [](const uint32_t* words, size_t count)
    {
        std::string list;
        for (size_t i = 0; i < count; ++i)
            list += std::format("{}{}u", i ? "," : "", words[i]);
        return list;
    };
    constexpr size_t kPartsAt = std::extent_v<decltype(MaterialStructure::header)> - render::kMaterialParts;
    return {{"MATERIAL_HEADER", listOf(structure.header, kPartsAt)},
            {"MATERIAL_PARTS", listOf(structure.header + kPartsAt, render::kMaterialParts)},
            {"MATERIAL_READS", listOf(structure.reads[0], sizeof(structure.reads) / sizeof(uint32_t))},
            {"MATERIAL_LAYERS", listOf(structure.layers[0], sizeof(structure.layers) / sizeof(uint32_t))}};
}

bool Fail(const std::string& why)
{
    std::fprintf(stderr, "denut_materials: error: %s\n", why.c_str());
    return false;
}

bool ReadList(const std::filesystem::path& path, std::vector<Version>* out)
{
    Bytes file;
    ListHeader header{};
    if (ReadFile(path, &file) && file.size() >= sizeof(header))
        std::memcpy(&header, file.data(), sizeof(header));
    if (header.magic != kListMagic || header.entryBytes != sizeof(ListEntry) ||
        file.size() != sizeof(header) + size_t{header.count} * sizeof(ListEntry))
        return Fail(path.string() + " isn't a list of materials");
    for (size_t i = 0; i < header.count; ++i)
    {
        ListEntry entry;
        std::memcpy(&entry, file.data() + sizeof(header) + i * sizeof(entry), sizeof(entry));
        out->push_back({entry.structure, entry.bundle, {}});
    }
    return true;
}

bool WriteList(const std::filesystem::path& path, const std::vector<Version>& versions)
{
    const ListHeader header{kListMagic, sizeof(ListEntry), static_cast<uint32_t>(versions.size())};
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(&header), sizeof(header));
    for (const Version& version : versions)
    {
        const ListEntry entry{version.structure, version.bundle};
        file.write(reinterpret_cast<const char*>(&entry), sizeof(entry));
    }
    file.close();
    return file || Fail("can't write " + path.string());
}

bool FindVersions(const std::filesystem::path& content, std::vector<Version>* out)
{
    std::vector<std::filesystem::path> models;
    std::error_code none; // without the content there are no versions, and the game draws everything the slow way
    if (std::filesystem::is_regular_file(content, none))
        return ReadList(content, out);
    for (const auto& entry : std::filesystem::directory_iterator(content / "model", none))
    {
        if (entry.path().extension() == ".json")
            models.push_back(entry.path());
    }
    std::vector<ModelMaterials> found(models.size());
    std::atomic<size_t> damaged{models.size()};
    ForEach(models.size(),
            [&](size_t i)
            {
                if (!CollectMaterials(models[i], &found[i]))
                    damaged = i;
            });
    if (damaged < models.size())
        return Fail("a damaged model: " + models[damaged].string());

    const std::map<std::string, uint32_t> order = OrderAssets(content);
    std::map<uint64_t, Version> versions;
    for (const ModelMaterials& model : found)
    {
        const auto place = order.find(model.asset);
        const uint32_t bundle = place == order.end() ? static_cast<uint32_t>(std::size(kBundles)) : place->second;
        for (const MaterialStructure& structure : model.structures)
        {
            Version& version = versions.try_emplace(render::HashOf(structure), Version{structure, bundle, {}}).first->second;
            if (version.structure != structure)
                return Fail("two materials with the same hash");
            version.bundle = std::min(version.bundle, bundle);
        }
    }
    for (auto& [hash, version] : versions)
        out->push_back(std::move(version));
    std::ranges::stable_sort(*out, {}, &Version::bundle);
    return true;
}

bool CompileVersions(const Compiler& compiler, const std::filesystem::path& path, std::vector<Version>* versions)
{
    std::mutex mutex;
    std::set<std::string> problems;
    ForEach(versions->size() * std::size(kVariants),
            [&](size_t i)
            {
                Version& version = (*versions)[i / std::size(kVariants)];
                const size_t variant = i % std::size(kVariants);
                std::vector<Macro> macros = MacrosOf(version.structure);
                if (kVariants[variant])
                    macros.push_back({kVariants[variant], "1"});
                std::string why;
                if (compiler.Compile(path, macros, &version.code[variant], &why))
                    return;
                const std::lock_guard lock(mutex);
                problems.insert(why);
            });
    for (const std::string& why : problems)
        Fail(why);
    return problems.empty();
}

// Versions often come out the same, so each bytecode is there once.
bool Write(const std::filesystem::path& path, const std::vector<Version>& versions)
{
    const size_t start = sizeof(render::MaterialShadersHeader) + versions.size() * sizeof(render::MaterialShader);
    std::vector<render::MaterialShader> table;
    std::map<Bytes, uint32_t> places;
    Bytes code;
    const auto place = [&](const Bytes& bytes)
    {
        const auto [found, added] = places.try_emplace(bytes, static_cast<uint32_t>(start + code.size()));
        if (added)
            code.insert(code.end(), bytes.begin(), bytes.end());
        return found->second;
    };
    for (const Version& version : versions)
    {
        table.push_back({render::HashOf(version.structure), place(version.code[0]),
                         static_cast<uint32_t>(version.code[0].size()), place(version.code[1]),
                         static_cast<uint32_t>(version.code[1].size())});
    }
    const auto first = std::ranges::count_if(versions, [](const Version& version) { return version.bundle < kFirstBundles; });
    const render::MaterialShadersHeader header{render::kMaterialShadersMagic, static_cast<uint32_t>(table.size()),
                                               static_cast<uint32_t>(first), 0};
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(&header), sizeof(header));
    file.write(reinterpret_cast<const char*>(table.data()), static_cast<std::streamsize>(table.size() * sizeof(table[0])));
    file.write(reinterpret_cast<const char*>(code.data()), static_cast<std::streamsize>(code.size()));
    file.close();
    if (!file)
        return Fail("can't write " + path.string());
    std::printf("%zu materials, %u of them the title's and the menu's, %zu shaders, %zu KB\n", versions.size(),
                header.firstCount, places.size(), code.size() / 1024);
    return true;
}
} // namespace

int main(int count, char** arguments)
{
    if (count != 4 && count != 6)
    {
        Fail("needs the shader, the content folder and the file to write, and for Vulkan the compiler and its flags");
        return 1;
    }
    std::vector<Version> versions;
    if (std::string_view(arguments[1]) == "--list")
        return FindVersions(arguments[2], &versions) && WriteList(arguments[3], versions) ? 0 : 1;
    const std::unique_ptr<Compiler> compiler = count == 6
                                                   ? materials::MakeVulkanCompiler(arguments[4], arguments[5])
                                                   : materials::MakeDirect3DCompiler();
    if (!compiler)
    {
        Fail(count == 6 ? "the Vulkan SDK's shader compiler can't be used" : "there's no Direct3D here");
        return 1;
    }
    materials::RunInBackground();
    const bool done = FindVersions(arguments[2], &versions) && CompileVersions(*compiler, arguments[1], &versions) &&
                      Write(arguments[3], versions);
    return done ? 0 : 1;
}
