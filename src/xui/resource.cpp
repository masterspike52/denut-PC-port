#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "core/caff.h"
#include "game/app.h"
#include "game/font_renderer.h"
#include "libraries/xui.h"
#include "xui/core.h"
#include "xui/object.h"
#include "xui/render.h"

namespace
{
constexpr int32_t kErrorLocator = static_cast<int32_t>(0x80300012u);
constexpr int32_t kErrorNoFile = static_cast<int32_t>(0x80300013u);
constexpr int32_t kErrorNoProtocol = static_cast<int32_t>(0x8030001Bu);
constexpr int32_t kErrorTypefaceLocator = static_cast<int32_t>(0x8030001Fu);
constexpr std::u16string_view kSeparator = u"://";

struct Protocol
{
    std::u16string name;
    AssetManagerProtocol* protocol;
};
std::vector<Protocol> g_protocols;   // dword_82DAA804
std::recursive_mutex g_resourceLock; // stru_82DAA7E4

struct Typeface
{
    std::u16string name;
    std::u16string locator;
    std::u16string fallback;
    std::u16string reserved;
    XuiTypeface descriptor{};
};
std::vector<std::unique_ptr<Typeface>> g_typefaces; // dword_82DAA690
std::u16string g_defaultTypeface;                   // dword_82DAA68C
std::recursive_mutex g_typefaceLock;                // stru_82DAA670

struct Locator
{
    std::u16string protocol;
    std::u16string path;
    std::u16string entry; // the file in the package at path
    bool hasEntry = false;
};

// 0x82A2A970. A '#' with nothing behind it stays part of the path.
bool SplitLocator(std::u16string_view text, Locator* locator)
{
    const size_t separator = text.find(kSeparator);
    if (separator == std::u16string_view::npos)
        return false;
    locator->protocol = text.substr(0, separator);
    const std::u16string_view rest = text.substr(separator + kSeparator.size());
    const size_t hash = rest.find(u'#');
    if (hash == std::u16string_view::npos)
    {
        locator->path = rest;
        return true;
    }
    locator->hasEntry = true;
    locator->entry = rest.substr(hash + 1);
    locator->path = locator->entry.empty() ? rest : rest.substr(0, hash);
    return true;
}

// 0x82A4A798
bool ParseHex(std::u16string_view text, uint32_t* number)
{
    *number = 0;
    for (const char16_t c : text)
    {
        uint32_t digit;
        if (c >= u'0' && c <= u'9')
            digit = c - u'0';
        else if (c >= u'A' && c <= u'F')
            digit = c - u'A' + 10u;
        else if (c >= u'a' && c <= u'f')
            digit = c - u'a' + 10u;
        else
            return false;
        *number = *number << 4 | digit;
    }
    return true;
}

uint32_t ReadU16(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 8 | at[1];
}

uint32_t ReadU32(const uint8_t* at)
{
    return ReadU16(at) << 16 | ReadU16(at + 2);
}

// 0x82A48B88
char16_t NormalizeNameChar(char16_t c)
{
    if (c == u'\\')
        return u'/';
    return c >= u'A' && c <= u'Z' ? static_cast<char16_t>(c - u'A' + u'a') : c;
}

// 0x82A49410 and 0x82A49188. Finds a file of an XUIZ package by its name.
int32_t FindInPackage(const uint8_t* data, uint32_t size, std::u16string_view name, const uint8_t** file,
                      uint32_t* fileSize)
{
    constexpr uint32_t kMagic = 0x5855495A; // "XUIZ"
    constexpr uint32_t kHeaderSize = 22;
    if (name.empty())
        return kErrorLocator;
    if (size < kHeaderSize || ReadU32(data) != kMagic || ReadU32(data + 4) != 1 || ReadU32(data + 8) != size)
        return kXuiErrorBadPackage;
    const uint32_t directorySize = ReadU32(data + 16);
    const uint32_t count = ReadU16(data + 20);
    if (directorySize > size - kHeaderSize)
        return kXuiErrorBadPackage;
    const uint8_t* at = data + kHeaderSize;
    const uint8_t* const files = at + directorySize;
    for (uint32_t i = 0; i < count; ++i)
    {
        constexpr uint32_t kEntryHeadSize = 9;
        if (static_cast<size_t>(files - at) < kEntryHeadSize)
            return kXuiErrorBadPackage;
        const uint32_t entrySize = ReadU32(at);
        const uint32_t entryOffset = ReadU32(at + 4);
        const uint32_t length = at[8];
        at += kEntryHeadSize;
        if (static_cast<size_t>(files - at) < length * 2)
            return kXuiErrorBadPackage;
        bool same = length == name.size();
        for (uint32_t c = 0; same && c < length; ++c)
            same = NormalizeNameChar(static_cast<char16_t>(ReadU16(at + c * 2))) == NormalizeNameChar(name[c]);
        at += length * 2;
        if (!same)
            continue;
        const uint32_t room = size - kHeaderSize - directorySize;
        if (entryOffset > room || entrySize > room - entryOffset)
            return kXuiErrorBadPackage;
        *file = files + entryOffset;
        *fileSize = entrySize;
        return kXuiOk;
    }
    return kErrorNoFile;
}

int32_t CopyBlock(const uint8_t* from, uint32_t size, void** data, uint32_t* outSize)
{
    void* const copy = XuiAlloc(size);
    if (!copy)
        return kXuiErrorMemory;
    std::memcpy(copy, from, size);
    *data = copy;
    *outSize = size;
    return kXuiOk;
}

// 0x82A4AD50, the memory protocol's: the path is the address and the size in hexadecimal.
int32_t FindMemory(std::u16string_view path, const uint8_t** data, uint32_t* size)
{
    const size_t comma = path.find(u',');
    if (comma == std::u16string_view::npos)
        return kErrorLocator;
    uint32_t address = 0;
    if (!ParseHex(path.substr(0, comma), &address) || !ParseHex(path.substr(comma + 1), size))
        return kXuiErrorArgument;
    *data = Caff_Pointer(address);
    return *data ? kXuiOk : kXuiErrorArgument;
}

// 0x82A2AD98
int32_t ReadStream(AssetStream* stream, void** data, uint32_t* size)
{
    int32_t result = stream->Seek(1, 0);
    if (result < 0)
        return result;
    const uint32_t remaining = stream->GetRemaining();
    void* const block = XuiAlloc(remaining);
    if (!block)
        return kXuiErrorMemory;
    result = stream->Read(block, remaining, size);
    if (result < 0)
    {
        XuiFree(block);
        return result;
    }
    *data = block;
    return kXuiOk;
}

int32_t ReadProtocolFile(const Locator& locator, void** data, uint32_t* size)
{
    AssetManagerProtocol* protocol = nullptr;
    for (const Protocol& known : g_protocols)
    {
        if (known.name == locator.protocol)
            protocol = known.protocol;
    }
    if (!protocol)
        return kErrorNoProtocol;
    protocol->AddRef();
    AssetStream* stream = nullptr;
    int32_t result = protocol->Open(locator.path.c_str(), &stream);
    if (result >= 0)
    {
        result = ReadStream(stream, data, size);
        stream->Release();
    }
    protocol->Release();
    return result;
}

// 0x82A2AE98
bool IsFileName(const char16_t* path)
{
    if (!path || !*path)
        return false;
    const char16_t last = std::u16string_view(path).back();
    return last != u'#' && last != u'/' && last != u'\\';
}

size_t FindTypeface(std::u16string_view name)
{
    size_t index = 0;
    while (index < g_typefaces.size() && g_typefaces[index]->name != name)
        ++index;
    return index;
}

const char16_t* TextOrNull(const std::u16string& text)
{
    return text.empty() ? nullptr : text.c_str();
}

bool HasSemicolon(const char16_t* text)
{
    return text && std::u16string_view(text).find(u';') != std::u16string_view::npos;
}
} // namespace

// 0x82A2AE60
bool XuiTypeface_IsLocator(const char16_t* path)
{
    return path && std::u16string_view(path).find(kSeparator) != std::u16string_view::npos;
}

// 0x82A2AF08. The path's leading "../" go up from the base path's folder.
int32_t XuiResourceComposeLocator(char16_t** out, const char16_t* basePath, const char16_t* path)
{
    if (!basePath || !path || !out)
        return kXuiErrorArgument;
    *out = nullptr;
    Locator base;
    if (XuiTypeface_IsLocator(path) || !IsFileName(path) || !SplitLocator(basePath, &base))
        return kErrorLocator;

    std::u16string_view relative = path;
    size_t folders = 1;
    while (relative.starts_with(u"../") || relative.starts_with(u"..\\"))
    {
        relative.remove_prefix(3);
        ++folders;
    }
    std::u16string& name = base.hasEntry ? base.entry : base.path;
    bool more = true;
    size_t end = name.size();
    size_t kept = 0;
    for (; folders; --folders)
    {
        if (!more)
            return kErrorLocator;
        const size_t slash = std::u16string_view(name).substr(0, end).find_last_of(u"/\\");
        more = slash != std::u16string_view::npos && slash != 0;
        kept = slash == std::u16string_view::npos ? 0 : slash + 1;
        end = more ? slash : 0;
    }
    name.resize(kept);
    name += relative;

    std::u16string locator = base.protocol;
    locator += kSeparator;
    locator += base.path;
    if (base.hasEntry)
    {
        if (locator.find(u'#') == std::u16string::npos)
            locator += u'#';
        locator += base.entry;
    }
    return XuiClass_XuiCopyString(out, locator.c_str());
}

int32_t XuiResource_Load(const char16_t* locator, void** data, uint32_t* size)
{
    if (!locator || !*locator || !data || !size)
        return kXuiErrorArgument;
    *data = nullptr;
    *size = 0;
    Locator parts;
    if (!SplitLocator(locator, &parts))
        return kErrorLocator;

    const std::scoped_lock lock(g_resourceLock);
    const uint8_t* block = nullptr;
    void* owned = nullptr;
    uint32_t blockSize = 0;
    int32_t result;
    if (parts.protocol == u"memory")
    {
        result = FindMemory(parts.path, &block, &blockSize);
    }
    else
    {
        result = ReadProtocolFile(parts, &owned, &blockSize);
        block = static_cast<const uint8_t*>(owned);
    }
    if (result < 0)
        return result;
    if (parts.hasEntry)
    {
        result = FindInPackage(block, blockSize, parts.entry, &block, &blockSize);
    }
    else if (owned)
    {
        *data = owned;
        *size = blockSize;
        return kXuiOk;
    }
    if (result >= 0)
        result = CopyBlock(block, blockSize, data, size);
    XuiFree(owned);
    return result;
}

// 0x82A2BB20
int32_t XuiResourceLoadAllNoLoc(const char16_t* path, void** data, uint32_t* size)
{
    return XuiResource_Load(path, data, size);
}

// 0x82A2BC70. oldProtocol gets the protocol that had the name before; without it that one is let go.
int32_t XuiResourceRegisterProtocol(AssetManagerProtocol* protocol, void* oldProtocol)
{
    if (!protocol)
        return kXuiErrorArgument;
    if (!protocol->CanRegister())
        return kXuiErrorUnexpected;
    const char16_t* const name = protocol->GetName();
    if (!name || !*name)
        return kXuiErrorUnexpected;
    const int32_t result = protocol->OnRegister();
    if (result < 0)
        return result;

    AssetManagerProtocol* old = nullptr;
    {
        const std::scoped_lock lock(g_resourceLock);
        for (size_t i = 0; i < g_protocols.size(); ++i)
        {
            if (g_protocols[i].name != name)
                continue;
            old = g_protocols[i].protocol;
            g_protocols.erase(g_protocols.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
        g_protocols.push_back({name, protocol});
        protocol->AddRef();
    }
    if (oldProtocol)
        std::memcpy(oldProtocol, &old, sizeof(old));
    else if (old)
        old->Release();
    return kXuiOk;
}

// 0x82A2BB80
int32_t XuiResource_UnregisterProtocol(const char16_t* protocol)
{
    const std::scoped_lock lock(g_resourceLock);
    for (size_t i = 0; i < g_protocols.size(); ++i)
    {
        if (g_protocols[i].name != protocol)
            continue;
        g_protocols[i].protocol->Release();
        g_protocols.erase(g_protocols.begin() + static_cast<ptrdiff_t>(i));
        break;
    }
    return kXuiOk;
}

// 0x82A2BBF8
void XuiResource_Uninit()
{
    const std::scoped_lock lock(g_resourceLock);
    for (const Protocol& known : g_protocols)
        known.protocol->Release();
    g_protocols.clear();
}

// 0x82A236B0
const XuiTypeface* XuiTypeface_Find(const char16_t* name)
{
    if (!name)
        return nullptr;
    const std::scoped_lock lock(g_typefaceLock);
    const size_t index = FindTypeface(name);
    return index < g_typefaces.size() ? &g_typefaces[index]->descriptor : nullptr;
}

// 0x82A23730
const XuiTypeface* XuiTypeface_Default()
{
    const std::scoped_lock lock(g_typefaceLock);
    return g_defaultTypeface.empty() ? nullptr : XuiTypeface_Find(g_defaultTypeface.c_str());
}

// 0x82A239A8
int32_t XuiRegisterTypeface(const struct XuiTypeface* typeface, int32_t isDefault)
{
    if (!typeface || !typeface->name || HasSemicolon(typeface->name) || HasSemicolon(typeface->locator) ||
        HasSemicolon(typeface->fallback))
        return kXuiErrorArgument;
    if (!XuiTypeface_IsLocator(typeface->locator) ||
        (typeface->reserved && *typeface->reserved && !XuiTypeface_IsLocator(typeface->reserved)))
        return kErrorTypefaceLocator;

    auto copy = std::make_unique<Typeface>();
    copy->name = typeface->name;
    copy->locator = typeface->locator;
    if (typeface->fallback)
        copy->fallback = typeface->fallback;
    if (typeface->reserved)
        copy->reserved = typeface->reserved;
    copy->descriptor = {copy->name.c_str(), copy->locator.c_str(), TextOrNull(copy->fallback), typeface->baselineAdjust,
                        TextOrNull(copy->reserved)};

    const std::scoped_lock lock(g_typefaceLock);
    XuiUnregisterTypeface(typeface->name);
    if (isDefault)
        g_defaultTypeface = copy->name;
    g_typefaces.push_back(std::move(copy));
    return kXuiOk;
}

// 0x82A237E0. The default one changes only when the first is taken out, to the one after it.
int32_t XuiUnregisterTypeface(const char16_t* name)
{
    if (!name)
        return kXuiErrorArgument;
    const std::scoped_lock lock(g_typefaceLock);
    const size_t index = FindTypeface(name);
    if (index >= g_typefaces.size())
        return kXuiOk;
    if (index == 0)
        g_defaultTypeface = g_typefaces.size() > 1 ? g_typefaces[1]->name : std::u16string();
    g_typefaces.erase(g_typefaces.begin() + static_cast<ptrdiff_t>(index));
    return kXuiOk;
}

// 0x82A23750
void XuiTypefaces_Uninit()
{
    const std::scoped_lock lock(g_typefaceLock);
    g_typefaces.clear();
    g_defaultTypeface.clear();
}
