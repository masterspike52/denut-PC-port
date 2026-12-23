#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"

namespace
{
struct Skin
{
    std::shared_ptr<XuiXurFile> file;
    std::u16string path;
};
struct SkinVisual
{
    XuiXurObject* node;
    const Skin* skin;
};

// The files stay until XuiVisuals_Uninit, as lists keep the nodes their items are made from.
std::vector<std::unique_ptr<Skin>> g_skins;
std::map<std::u16string, SkinVisual> g_visuals;
std::map<std::u16string, std::u16string> g_skinPaths; // by prefix
std::u16string g_defaultSkinPath;

// 0x82A2A348. No path takes the prefix's away.
void XuiXur_SetSkinSource(const char16_t* path, const char16_t* prefix)
{
    if (!prefix)
        g_defaultSkinPath = path ? path : u"";
    else if (path)
        g_skinPaths[prefix] = path;
    else
        g_skinPaths.erase(prefix);
}
} // namespace

// 0x82202400
int32_t XuiVisual_Find(const char16_t* name, const char16_t* prefix, XuiXurObject** object, const char16_t** path,
                       int32_t* prefixed)
{
    if (!name || !object || !path || !prefixed)
        return kXuiErrorArgument;
    *object = nullptr;
    *path = nullptr;
    *prefixed = 0;
    std::lock_guard lock(XuiLock());
    auto found = g_visuals.end();
    if (prefix)
    {
        found = g_visuals.find(std::u16string(prefix) + name);
        *prefixed = found != g_visuals.end();
    }
    if (found == g_visuals.end())
        found = g_visuals.find(name);
    if (found == g_visuals.end())
        return kXuiErrorNoFrames;
    *object = found->second.node;
    *path = found->second.skin->path.c_str();
    return kXuiOk;
}

// 0x821EE1E8. One that's being made already can't hold itself.
int32_t XuiVisual_Create(const char16_t* name, const char16_t* prefix, void** visual, uint32_t flags)
{
    *visual = nullptr;
    std::lock_guard lock(XuiLock());
    XuiXurObject* node = nullptr;
    const char16_t* path = nullptr;
    int32_t prefixed = 0;
    int32_t result = XuiVisual_Find(name, prefix, &node, &path, &prefixed);
    if (result < 0)
        return result;
    if (node->busy)
        return kXuiErrorNoVisual;
    node->busy = true;
    result = XuiLoad_XuiCreateFromNode_82A29780(node, visual, 0, (flags & 1) == 0, 1);
    node->busy = false;
    if (prefixed && result >= 0)
        XuiElementSetVisualPrefix(*visual, prefix);
    return result;
}

// 0x82A29788
int32_t XuiVisual_Create_thunk(const char16_t* name, const char16_t* prefix, void** visual)
{
    return XuiVisual_Create(name, prefix, visual, 0);
}

// 0x82A2A728
int32_t XuiLoadVisualFromBinary(const char16_t* path, const char16_t* prefix)
{
    auto skin = std::make_unique<Skin>();
    const int32_t result = XuiXur_Load(path, &skin->file);
    if (result < 0)
        return result;
    skin->path = path;
    std::lock_guard lock(XuiLock());
    XuiXur_SetSkinSource(path, prefix);
    const Skin* const kept = g_skins.emplace_back(std::move(skin)).get();
    for (XuiXurObject& node : kept->file->root.children)
    {
        const XUIElementPropVal* const id = XuiXurObject_Property(&node, u"Id");
        if (!id || id->type != kXuiValueString || !XuiValue_String(id))
            continue;
        std::u16string name = prefix ? prefix : u"";
        name += XuiValue_String(id);
        // The first that's there already ends it.
        if (!g_visuals.try_emplace(std::move(name), SkinVisual{&node, kept}).second)
            return kXuiErrorFail;
    }
    return kXuiOk;
}

// 0x82A2A5D8
int32_t XuiFreeVisuals(const char16_t* prefix)
{
    std::lock_guard lock(XuiLock());
    if (!prefix)
    {
        g_visuals.clear();
        return kXuiOk;
    }
    std::erase_if(g_visuals, [prefix](const auto& visual) { return visual.first.starts_with(prefix); });
    XuiXur_SetSkinSource(nullptr, prefix);
    return kXuiOk;
}

void XuiVisuals_Uninit()
{
    std::lock_guard lock(XuiLock());
    g_visuals.clear();
    g_skinPaths.clear();
    g_defaultSkinPath.clear();
    g_skins.clear();
}

// 0x82A28680
const char16_t* XuiSkinLocator(const char16_t* prefix)
{
    std::lock_guard lock(XuiLock());
    if (!prefix)
        return g_defaultSkinPath.empty() ? nullptr : g_defaultSkinPath.c_str();
    const auto found = g_skinPaths.find(prefix);
    return found == g_skinPaths.end() ? nullptr : found->second.c_str();
}

// 0x82A331E8
int32_t XuiImage_ComposePath(char16_t** out, void* element, const char16_t* path)
{
    if (XuiTypeface_IsLocator(path))
        return XuiClass_XuiCopyString(out, path);
    return XuiResourceComposeLocator(out, element ? XuiElementGetBasePath(element) : XuiSkinLocator(nullptr), path);
}
