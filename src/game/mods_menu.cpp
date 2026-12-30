#include "game/mods_menu.h"

#include <algorithm>
#include <string>
#include <vector>

#include "assets/content.h"
#include "assets/mods.h"
#include "core/string_util.h"
#include "game/picture_texture.h"
#include "game/xui_list.h"
#include "render/shader_resources.h"
#include "scripting/scripts.h"

namespace
{
constexpr uint16_t kIconResource = 996; // by the number in cmake/shaders.cmake
constexpr int32_t kMostLetters = 64;

// What the player wants, which mods that change the game's files only follow at the next start.
std::vector<bool>& Wanted()
{
    static std::vector<bool> wanted = []
    {
        std::vector<bool> isOn;
        for (const assets::Mod& mod : assets::Content_Mods())
            isOn.push_back(mod.isOn);
        return isOn;
    }();
    return wanted;
}

bool HasMod(int32_t index)
{
    return index >= 0 && index < static_cast<int32_t>(assets::Content_Mods().size());
}

// The game's font has capitals only for these menus, and a folder's underscores stand for spaces.
void WriteName(const std::string& name, char16_t (&out)[kMostLetters])
{
    int32_t length = 0;
    for (const char letter : name)
    {
        if (length == kMostLetters - 1)
            break;
        const auto byte = static_cast<unsigned char>(letter);
        if ((byte & 0xC0) == 0x80) // the rest of a letter that isn't ASCII
            continue;
        const bool isSmall = letter >= 'a' && letter <= 'z';
        out[length++] = byte >= 0x80      ? u'?'
                        : letter == '_' ? u' '
                                        : static_cast<char16_t>(isSmall ? letter - 'a' + 'A' : letter);
    }
    out[length] = 0;
}

D3DTexture* LoadIcon(void*)
{
    static std::vector<uint8_t> texels; // the renderer reads these whenever the texture goes to the graphics card
    static D3DTexture* const icon = PictureTexture_Make(render::ShaderResource(kIconResource), &texels);
    return icon;
}

void KeepIcon(void*) {} // every menu shows the same one
} // namespace

int32_t ModsMenu_Count()
{
    return std::max(static_cast<int32_t>(assets::Content_Mods().size()), 1);
}

void ModsMenu_GetText(int32_t index, char16_t* text, int32_t size)
{
    if (!HasMod(index))
    {
        WString_CopyS(text, static_cast<size_t>(size), u"NO MODS IN THE MODS FOLDER");
        return;
    }
    const assets::Mod& mod = assets::Content_Mods()[static_cast<size_t>(index)];
    const bool isWanted = Wanted()[static_cast<size_t>(index)];
    char16_t name[kMostLetters];
    WriteName(mod.name, name);
    const char16_t* note = u"";
    if (mod.changesFiles && isWanted != mod.isOn)
        note = u" (AFTER RESTART)";
    else if (scripting::HasFailed(mod.name))
        note = u" (HAS AN ERROR)";
    WString_Printf(text, static_cast<size_t>(size), u"%s: %s%s", name, isWanted ? u"ON" : u"OFF", note);
}

void ModsMenu_Step(int32_t index)
{
    if (!HasMod(index))
        return;
    std::vector<bool>& wanted = Wanted();
    wanted[static_cast<size_t>(index)] = !wanted[static_cast<size_t>(index)];
    std::vector<std::string> off;
    for (size_t i = 0; i < wanted.size(); ++i)
    {
        if (!wanted[i])
            off.push_back(assets::Content_Mods()[i].name);
    }
    assets::Content_KeepModsOff(off);
    const assets::Mod& mod = assets::Content_Mods()[static_cast<size_t>(index)];
    if (!mod.changesFiles)
        scripting::SetOn(mod, wanted[static_cast<size_t>(index)]);
}

void ModsMenu_SetIcon(GameListItem* item, int32_t column)
{
    ListItem_SetImageCallback(item, column, LoadIcon, nullptr, KeepIcon);
}
