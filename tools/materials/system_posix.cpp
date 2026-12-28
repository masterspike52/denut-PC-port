#include "compiler.h"

#include <dlfcn.h>
#include <unistd.h>

namespace materials
{
std::unique_ptr<Compiler> MakeDirect3DCompiler()
{
    return nullptr;
}

void RunInBackground()
{
    constexpr int kBehind = 10;
    [[maybe_unused]] const int now = ::nice(kBehind);
}

void* FindInLibrary(const std::filesystem::path& library, const char* name)
{
    void* const module = ::dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    return module ? ::dlsym(module, name) : nullptr;
}
} // namespace materials
