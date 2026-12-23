#include "game/progress_box.h"

#include "game/loading_screen.h"
#include "game/profiles.h"
#include "game/session.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kProgressBoxScene = 99;
constexpr uint32_t kNoScene = 0xFFFFFFFFu;
constexpr uint8_t kSharedSlot = 255;
constexpr int32_t kButtonBarButtons = 256;
constexpr int32_t kSelectSound = 0; // frontend sound 0

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

void CloseButtonBar(ProgressBox* box)
{
    if (box->buttonBarScene == kNoScene)
        return;
    App_CloseScene(g_app, &box->buttonBarScene, 1);
    box->buttonBarScene = kNoScene;
}
} // namespace

void* g_progressBoxClass;     // 0x82E10550
void* g_progressBoxBaseClass; // 0x82E1054C

// 0x82598E00
int32_t ProgressBox_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const box = new ProgressBox();
    if (!box)
        return static_cast<int32_t>(0x8007000Eu);
    box->object = object;
    *instance = box;
    return 0;
}

ProgressBox::ProgressBox() : UIScene(kProgressBoxScene) {}

// 0x82598E90 is the deleting form: UIScene's destructor, then Mem_Free.
ProgressBox::~ProgressBox() = default;

// 0x82598EE8. Shows the title and opens a button bar with only B, labelled as asked.
int32_t ProgressBox::OnInit(const void* data)
{
    const auto* const params = static_cast<const ProgressBoxParams*>(data);
    Profile* const owner = Owner(this);
    XuiElementGetChildById(object, u"buttonCancel", &cancelButton);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"progressSlider", &progressSlider);
    usesSceneStacks = 1;
    Common_util_82A25780(titleText, params->title);
    onCancel = params->onCancel;
    context = params->context;
    buttonBarScene = Common_util_825553C8(owner, kButtonBarButtons, 0);
    Common_util_82555650(buttonBarScene, "", "", "", "", "", "", "");
    Class8214D060_util_82555500(buttonBarScene, params->cancelLabel);
    isCancelled = 0;
    return 1;
}

// 0x82598FD8
void ProgressBox::vf5()
{
    CloseButtonBar(this);
}

// 0x82599030. Once cancelled, closes its button bar and itself.
void ProgressBox::vf6(float)
{
    if (!isCancelled)
        return;
    isCancelled = 0;
    CloseButtonBar(this);
    Common_util_823B36D0(this);
}

// 0x825990A8. The cancel button calls back, which closes the box unless it says no.
int32_t ProgressBox::vf13(void* source, int32_t, uint8_t)
{
    Profile* const owner = Owner(this);
    if (source != cancelButton)
        return 0;
    const bool close = onCancel ? onCancel(context, owner) : true;
    Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    if (close)
        isCancelled = 1;
    return 1;
}
