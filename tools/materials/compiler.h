#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// The shader compilers that denut_materials uses, and what else each system does its own way.
namespace materials
{
using Bytes = std::vector<uint8_t>;

struct Macro
{
    const char* name;
    std::string value;
};

class Compiler
{
public:
    virtual ~Compiler() = default;
    // The pixel shader main. Several threads may call it at once; why is what's wrong when it fails.
    virtual bool Compile(const std::filesystem::path& shader, const std::vector<Macro>& macros, Bytes* out,
                         std::string* why) const = 0;
};
// Vulkan's, with the Vulkan SDK's dxcompiler and a file with what to tell it, a word a line. Null when it can't be used.
std::unique_ptr<Compiler> MakeVulkanCompiler(const std::filesystem::path& library, const std::filesystem::path& flags);
std::unique_ptr<Compiler> MakeDirect3DCompiler(); // null where there's no Direct3D

void RunInBackground(); // behind all else that the PC does
void* FindInLibrary(const std::filesystem::path& library, const char* name); // which stays loaded; null when it isn't there
} // namespace materials
