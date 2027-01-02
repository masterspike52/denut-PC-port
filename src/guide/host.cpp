#include "guide/host.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "guide.h"
#include "guide/drawing.h"
#include "guide/leaderboards.h"
#include "imgui.h"
#include "net/sessions.h"
#include "online/client.h"
#include "platform/keyboard.h"
#include "platform/pads.h"
#include "platform/paths.h"
#include "platform/platform.h"
#include "platform/storage.h"
#include "platform/ui_input.h"
#include "render/overlay.h"
#include "xam/achievements.h"
#include "xam/text.h"
#include "xam/xam.h"

namespace guide
{
namespace
{
using Clock = std::chrono::steady_clock;
using platform::ui_input::Event;
using platform::ui_input::Kind;

constexpr const char* kTitleName = "Banjo-Kazooie: Nuts & Bolts";
constexpr auto kIdleFrame = std::chrono::microseconds(16'667); // while nothing of it shows
constexpr auto kPadSearch = std::chrono::seconds(1);           // asking for one that isn't there takes long
constexpr auto kAchievementsAge = std::chrono::seconds(1);
constexpr float kLongestFrame = 0.1f;
constexpr float kStickRange = 32767.0f;
constexpr float kTriggerRange = 255.0f;

// Used on the renderer's thread alone, but for the names.
struct Host
{
    std::optional<Drawing> drawing;
    Clock::time_point lastFrame{};
    bool isShowing = false;
    uint32_t width = 1280; // the window's, as last known
    uint32_t height = 720;
    ImGuiKey keys[platform::keyboard::kMostKeys]{};
    size_t guideKey = platform::keyboard::kNoKey;
    Clock::time_point nextPadSearch[platform::pads::kMostPads]{};
    std::vector<rexglue_guide::Achievement> achievements;
    Clock::time_point achievementsRead{};

    std::mutex namesMutex;
    std::map<uint64_t, std::string> names; // of players the game showed cards of
};

Host& TheHost()
{
    static auto* const host = new Host; // the renderer's thread uses it to the very end
    return *host;
}

struct ButtonPair
{
    platform::pads::Button button;
    rexglue_guide::PadButton shown;
};
constexpr ButtonPair kButtons[] = {
    {platform::pads::kA, rexglue_guide::kPadSouth},
    {platform::pads::kB, rexglue_guide::kPadEast},
    {platform::pads::kX, rexglue_guide::kPadWest},
    {platform::pads::kY, rexglue_guide::kPadNorth},
    {platform::pads::kBack, rexglue_guide::kPadBack},
    {platform::pads::kGuide, rexglue_guide::kPadGuide},
    {platform::pads::kStart, rexglue_guide::kPadStart},
    {platform::pads::kLeftThumb, rexglue_guide::kPadLeftStick},
    {platform::pads::kRightThumb, rexglue_guide::kPadRightStick},
    {platform::pads::kLeftShoulder, rexglue_guide::kPadLeftShoulder},
    {platform::pads::kRightShoulder, rexglue_guide::kPadRightShoulder},
    {platform::pads::kUp, rexglue_guide::kPadUp},
    {platform::pads::kDown, rexglue_guide::kPadDown},
    {platform::pads::kLeft, rexglue_guide::kPadLeft},
    {platform::pads::kRight, rexglue_guide::kPadRight},
};

rexglue_guide::PadStyle StyleOf(platform::pads::Model model)
{
    using platform::pads::Model;
    switch (model)
    {
    case Model::PlayStation3:
        return {rexglue_guide::PadFamily::kPlayStation, 3};
    case Model::PlayStation4:
        return {rexglue_guide::PadFamily::kPlayStation, 4};
    case Model::PlayStation5:
        return {rexglue_guide::PadFamily::kPlayStation, 5};
    case Model::Switch:
        return {rexglue_guide::PadFamily::kSwitch};
    default:
        return {};
    }
}

bool ReadPad(int controller, rexglue_guide::PadState* state, rexglue_guide::PadStyle* style)
{
    const auto index = static_cast<uint32_t>(controller);
    Clock::time_point& nextSearch = TheHost().nextPadSearch[index];
    const Clock::time_point now = Clock::now();
    if (now < nextSearch)
        return false;
    platform::PadInput pad{};
    if (platform::pads::GetState(index, &pad))
    {
        nextSearch = now + kPadSearch;
        return false;
    }
    for (const ButtonPair& pair : kButtons)
        state->buttons[pair.shown] = (pad.buttons & pair.button) != 0;
    state->lx = static_cast<float>(pad.thumbLX) / kStickRange;
    state->ly = -static_cast<float>(pad.thumbLY) / kStickRange;
    state->lt = static_cast<float>(pad.leftTrigger) / kTriggerRange;
    state->rt = static_cast<float>(pad.rightTrigger) / kTriggerRange;
    *style = StyleOf(platform::pads::ModelOf(index));
    return true;
}

int64_t UnixTimeOf(uint64_t time) // from 100 ns units since 1601
{
    constexpr uint64_t kUnitsPerSecond = 10'000'000;
    constexpr uint64_t kSecondsTo1970 = 11'644'473'600;
    const uint64_t seconds = time / kUnitsPerSecond;
    return seconds > kSecondsTo1970 ? static_cast<int64_t>(seconds - kSecondsTo1970) : 0;
}

std::vector<rexglue_guide::Achievement> Achievements()
{
    Host& host = TheHost();
    const Clock::time_point now = Clock::now();
    if (!host.achievements.empty() && now - host.achievementsRead < kAchievementsAge)
        return host.achievements;
    host.achievementsRead = now;
    host.achievements.clear();
    for (const xam::ListedAchievement& listed : xam::ListedAchievements(0))
    {
        rexglue_guide::Achievement achievement;
        achievement.id = listed.id;
        achievement.label = xam::ToUtf8(listed.info->name);
        achievement.description = xam::ToUtf8(listed.info->earned);
        achievement.unachieved = xam::ToUtf8(listed.info->howTo);
        achievement.gamerscore = listed.info->score;
        achievement.unlocked = listed.isEarned;
        achievement.unlock_time = UnixTimeOf(listed.earnedAt);
        host.achievements.push_back(std::move(achievement));
    }
    return host.achievements;
}

online::Done Answer(std::function<void(const rexglue_guide::GameResult&)> done)
{
    return [done = std::move(done)](const std::string& problem) { done({problem.empty(), problem}); };
}

std::string HostedSession()
{
    XnKid session;
    return online::IsOnline() && net::FindInviteSession(&session) ? online::TextOf(session) : std::string();
}

void SendInvite(const std::string& name, const std::string&, std::function<void(const rexglue_guide::GameResult&)> done)
{
    const std::vector<online::Friend> friends = online::Friends();
    const auto found =
        std::find_if(friends.begin(), friends.end(), [&](const online::Friend& one) { return one.name == name; });
    if (found == friends.end())
        done({false, "They aren't on your friends list."});
    else
        online::SendInvites({found->xuid}, Answer(std::move(done)));
}

void AcceptInvite(const std::string& text, uint64_t inviter,
                  std::function<void(const rexglue_guide::GameResult&)> done)
{
    XnKid session;
    if (!online::ReadSession(text, &session))
        done({false, "That invite can't be read."});
    else
        online::JoinSession(session, inviter, true, Answer(std::move(done)));
}

std::string NameOf(uint64_t xuid)
{
    Host& host = TheHost();
    const std::lock_guard lock(host.namesMutex);
    const auto found = host.names.find(xuid);
    return found == host.names.end() ? std::string() : found->second;
}

rexglue_guide::Config MakeConfig()
{
    rexglue_guide::Config config;
    config.title_name = kTitleName;
    config.title_id = xam::kTitleId;
    config.presence = online::kPresence;
    config.data_dir = platform::NativePath(platform::UserFolder() + "\\guide");
    config.create_texture = [](uint32_t width, uint32_t height, const uint8_t* pixels)
    { return TheHost().drawing->MakeTexture(width, height, pixels); };
    config.destroy_texture = [](rexglue_guide::TextureId texture) { TheHost().drawing->DropTexture(texture); };
    config.blurred_game_frame = [](float sigma, float uv[4])
    {
        uv[0] = uv[1] = 0.0f;
        uv[2] = uv[3] = 1.0f;
        return TheHost().drawing->BlurredPicture(sigma);
    };
    config.pad = ReadPad;
    config.player_for_controller = [](int) { return 0; }; // the game has the one player
    config.achievements = Achievements;
    config.achievement_image = xam::AchievementImage;
    config.on_disk_thread = platform::DoOnDiskThread;
    config.leaderboards = Leaderboards;
    config.leaderboard = Leaderboard;
    config.leaderboard_score = LeaderboardScore;
    config.hold_input = xam::SetGuideUp;
    config.account_changed = online::AccountChanged;
    config.account_locked = []
    { return net::IsInSession() ? std::string("Leave the online game first.") : std::string(); };
    config.sign_in_at_startup = [] { return false; };
    config.hosted_session = HostedSession;
    config.send_invite = SendInvite;
    config.accept_invite = AcceptInvite;
    config.gamertag_of = NameOf;
    return config;
}

ImGuiKey KeyOf(std::string_view name)
{
    if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z')
        return static_cast<ImGuiKey>(ImGuiKey_A + (name[0] - 'a'));
    if (name.size() == 1 && name[0] >= '0' && name[0] <= '9')
        return static_cast<ImGuiKey>(ImGuiKey_0 + (name[0] - '0'));
    constexpr std::pair<std::string_view, ImGuiKey> kNamed[] = {
        {"up", ImGuiKey_UpArrow},       {"down", ImGuiKey_DownArrow},     {"left", ImGuiKey_LeftArrow},
        {"right", ImGuiKey_RightArrow}, {"space", ImGuiKey_Space},        {"enter", ImGuiKey_Enter},
        {"escape", ImGuiKey_Escape},    {"tab", ImGuiKey_Tab},            {"shift", ImGuiKey_LeftShift},
        {"ctrl", ImGuiKey_LeftCtrl},    {"alt", ImGuiKey_LeftAlt},        {"home", ImGuiKey_Home},
        {"end", ImGuiKey_End},          {"page_up", ImGuiKey_PageUp},     {"page_down", ImGuiKey_PageDown},
        {"delete", ImGuiKey_Delete},    {"backspace", ImGuiKey_Backspace}, {"insert", ImGuiKey_Insert},
    };
    for (const auto& [known, key] : kNamed)
    {
        if (known == name)
            return key;
    }
    return ImGuiKey_None;
}

void TakeKey(ImGuiIO& io, const Event& event)
{
    const Host& host = TheHost();
    if (event.number == host.guideKey && event.isDown)
        rexglue_guide::Toggle();
    const ImGuiKey key = host.keys[event.number];
    if (key == ImGuiKey_LeftShift)
        io.AddKeyEvent(ImGuiMod_Shift, event.isDown);
    else if (key == ImGuiKey_LeftCtrl)
        io.AddKeyEvent(ImGuiMod_Ctrl, event.isDown);
    else if (key == ImGuiKey_LeftAlt)
        io.AddKeyEvent(ImGuiMod_Alt, event.isDown);
    if (key != ImGuiKey_None)
        io.AddKeyEvent(key, event.isDown);
}

void TakeInput(ImGuiIO& io)
{
    for (const Event& event : platform::ui_input::Take())
    {
        switch (event.kind)
        {
        case Kind::Key:
            TakeKey(io, event);
            break;
        case Kind::Character:
            io.AddInputCharacter(event.number);
            break;
        case Kind::MouseMove:
            io.AddMousePosEvent(event.x, event.y);
            break;
        case Kind::MouseButton:
            io.AddMouseButtonEvent(static_cast<int>(event.number), event.isDown);
            break;
        case Kind::MouseWheel:
            io.AddMouseWheelEvent(0.0f, event.y);
            break;
        case Kind::FocusLost:
            io.AddFocusEvent(false);
            break;
        }
    }
}

// For each of the game's pictures; there are more of them than it needs while it's hidden.
void Frame(const render::OverlayTarget& target)
{
    Host& host = TheHost();
    const Clock::time_point now = Clock::now();
    const auto passed = now - host.lastFrame;
    if (!host.isShowing && passed < kIdleFrame)
        return;
    host.lastFrame = now;
    if (!host.drawing)
        host.drawing.emplace(target.backend);
    if (target.width && target.height)
    {
        host.width = target.width;
        host.height = target.height;
    }

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = {static_cast<float>(host.width), static_cast<float>(host.height)};
    io.DeltaTime = std::clamp(std::chrono::duration<float>(passed).count(), 1e-5f, kLongestFrame);
    TakeInput(io);
    ImGui::NewFrame();
    rexglue_guide::Draw();
    ImGui::Render();
    const ImDrawData& data = *ImGui::GetDrawData();
    host.isShowing = data.TotalIdxCount > 0;
    host.drawing->Draw(data, target);
}
} // namespace

void Start()
{
    Host& host = TheHost();
    for (size_t i = 0; i < platform::keyboard::KeyCount(); ++i)
        host.keys[i] = KeyOf(platform::keyboard::Name(i));
    host.guideKey = platform::keyboard::Find("f10");

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
    ImGui::GetPlatformIO().Platform_SetImeDataFn = [](ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData* data)
    { platform::ui_input::WantText(data->WantTextInput); };
    rexglue_guide::ConfigureFonts(io.Fonts);
    rexglue_guide::Install(MakeConfig());
    render::SetOverlay(Frame);
}

void ShowGamercard(uint64_t xuid, const std::string& name, std::function<void()> closed)
{
    if (!name.empty())
    {
        Host& host = TheHost();
        const std::lock_guard lock(host.namesMutex);
        host.names[xuid] = name;
    }
    rexglue_guide::ShowGamercard(xuid, std::move(closed));
}
} // namespace guide
