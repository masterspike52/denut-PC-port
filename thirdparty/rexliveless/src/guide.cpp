// The Guide: install, the dialog's frame, opening and closing, page stacks.

#include "guide.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "audio.h"
#include "guide_dialog.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "live.h"

namespace rexglue_guide {

using namespace ui;
using assets::Sound;

namespace {

// What the game asked the Guide to show, until it opens on it.
struct Request {
  enum class Kind { kAchievements, kSignIn, kGamercard } kind;
  uint64_t xuid = 0;
  std::function<void()> closed;
};
std::mutex g_requests_mutex;
std::vector<Request> g_requests;

// The game's text entry waiting for the on-screen keyboard.
std::mutex g_title_keyboard_mutex;
std::deque<KeyboardRequest> g_title_keyboards;

std::atomic<GuideDialog*> g_dialog{nullptr};

void Ask(Request request) {
  if (!g_dialog) {
    if (request.closed) request.closed();
    return;
  }
  std::lock_guard lock(g_requests_mutex);
  g_requests.push_back(std::move(request));
}

}  // namespace

std::mutex g_credits_mutex;

std::vector<Credit>& AppCredits() {
  static std::vector<Credit> credits;
  return credits;
}

GuideDialog::GuideDialog(Config config)
    : config_(std::move(config)),
      textures_(config_.create_texture, config_.destroy_texture),
      disk_(config_.on_disk_thread) {
  // REXGLUE_GUIDE_DATA lets a second copy on the same PC use another account.
  if (const char* dir = std::getenv("REXGLUE_GUIDE_DATA"); dir && *dir) config_.data_dir = dir;
  if (config_.title_name.empty()) config_.title_name = "This Game";
  input_.read = config_.pad;
  LoadPreferences();
  LayoutBlades();
  backend_ = &BackendFor(0);
  textures_.server_gamerpic = [this](int gamerpic) { return backend_->ServerGamerpic(gamerpic); };
}

GuideDialog::~GuideDialog() {
  // The game doesn't wait on a keyboard that's gone.
  keyboard_.Cancel();
  {
    std::lock_guard lock(g_title_keyboard_mutex);
    for (KeyboardRequest& r : g_title_keyboards) {
      if (r.done) r.done(std::nullopt);
    }
    g_title_keyboards.clear();
  }
  for (int user = 0; user < live::kMaxUsers; ++user) live::Attach(user, nullptr);
}

void GuideDialog::CaptureMouse() {
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(display_);
  ImGui::SetNextWindowFocus();
  ImGui::Begin("##rexglue_guide", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav);
  ImGui::End();
}

void GuideDialog::PumpTitleKeyboards() {
  if (keyboard_.active() || external_keyboard_open_) return;
  KeyboardRequest next;
  {
    std::lock_guard lock(g_title_keyboard_mutex);
    if (g_title_keyboards.empty()) return;
    next = std::move(g_title_keyboards.front());
    g_title_keyboards.pop_front();
  }
  keyboard_.Open(std::move(next));
}

void GuideDialog::PumpRequests() {
  std::vector<Request> requests;
  {
    std::lock_guard lock(g_requests_mutex);
    requests.swap(g_requests);
  }
  for (Request& r : requests) {
    switch (r.kind) {
      case Request::Kind::kAchievements: ShowTitleAchievements(); break;
      case Request::Kind::kSignIn: ShowTitleSignIn(); break;
      case Request::Kind::kGamercard: ShowTitleGamercard(r.xuid); break;
    }
    if (!r.closed) continue;
    if (screen_ == Screen::kClosed) r.closed();
    else title_closed_.push_back(std::move(r.closed));
  }
}

void GuideDialog::TellHost() {
  const Backend& player1 = *backends_[0];
  const Profile& me = player1.me();
  if (player1.signed_in() != told_signed_in_ || player1.connected() != told_connected_ ||
      me.gamertag != told_gamertag_ || me.xuid != told_xuid_) {
    told_signed_in_ = player1.signed_in();
    told_connected_ = player1.connected();
    told_gamertag_ = me.gamertag;
    told_xuid_ = me.xuid;
    if (config_.account_changed) config_.account_changed();
  }
  if (input_held() != told_held_) {
    told_held_ = !told_held_;
    if (config_.hold_input) config_.hold_input(told_held_);
  }
}

void GuideDialog::OnDraw(ImGuiIO& io) {
  const float dt = std::min(io.DeltaTime, 0.1f);
  time_ += dt;
  display_ = io.DisplaySize;
  SetScale(std::clamp(std::min(display_.y / 1080.0f, display_.x / 1920.0f), 0.5f, 4.0f));
  textures_.Warm();
  disk_.Pump();
  if (screen_ != Screen::kClosed) backend_->Browse();
  for (auto& b : backends_) {
    if (b) b->Update(time_);
  }
  live::Pump();
  WatchAchievements();
  ReportTitle();
  PumpExternalKeyboard();
  PumpPhotoPicks();
  PumpThemeImagePicks();
  FollowSelectedTheme();
  PumpMenus();
  // A designer left some other way than Back (a page stack reset) has nothing
  // to show for.
  if (draft_ && !DesignerOpen()) draft_.reset();
  ApplyShownTheme();

  NavInput in = input_.Poll(dt, keyboard_.active(), screen_ == Screen::kClosed ? -1 : controller_);
  pad_ = in.pad_used;
  Startup();

  // The app's keyboard is up for the Guide: it has the screen and the input.
  if (external_keyboard_open_) {
    toggle_requested_ = false;
    window_holds_input_ = false;
    DrawServerWarning(ImGui::GetForegroundDrawList());
    DrawToasts(ImGui::GetForegroundDrawList(), dt);
    return;
  }

  // The on-screen keyboard has the input, over the Guide when that's up (its
  // own text entry) or over the game (the title's).
  PumpTitleKeyboards();
  if (keyboard_.active()) {
    toggle_requested_ = false;
    window_holds_input_ = false;
    CaptureMouse();
    // Typing on the physical keyboard: hosts only turn the window's text input
    // on for an ImGui text field, which this keyboard isn't. So tell ImGui one
    // wants text this frame; it's off again once the keyboard closes.
    ImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    if (screen_ != Screen::kClosed) {
      Draw(fg);
    } else {
      // Over the game: blurred and darkened behind it, as the Guide is.
      blurred_ = DrawBlurredGame(fg, 1.0f);
      fg->AddRectFilled(ImVec2(0, 0), display_, WithAlpha(color::kBackdrop, blurred_ ? 0.65f : 1.0f));
    }
    keyboard_.Update(in, display_, dt);
    // The theme's picture across its top, as on the open blade.
    keyboard_.Draw(fg, textures_, display_, screen_ != Screen::kClosed,
                   [this](ImDrawList* dl, ImVec2 p0, ImVec2 p1) { DrawThemeBackground(dl, p0, p1, 0.0f, 1.0f); });
    if (!keyboard_.active()) drain_ = true;  // until the closing press is let go
    DrawServerWarning(ImGui::GetForegroundDrawList());
    DrawToasts(ImGui::GetForegroundDrawList(), dt);
    textures_.EndFrame();
    return;
  }

  if (toggle_requested_.exchange(false)) {
    // The keyboard's Guide key: player 1's.
    if (screen_ != Screen::kClosed && !closing_) Close();
    else if (screen_ == Screen::kClosed) OpenFor(0, -1);
  } else if (in.guide_from >= 0) {
    const int player = PlayerFor(in.guide_from);
    if (player < 0) {
      // A controller that's no player: nothing to open.
    } else if (screen_ == Screen::kClosed) {
      OpenFor(player, in.guide_from);
    } else if (!closing_ && player == user_) {
      Close();
    } else if (!closing_ && !busy_ && !keyboard_.active()) {
      OpenFor(player, in.guide_from);  // another player's Guide button: theirs now
    }
  }
  PumpRequests();

  if (screen_ != Screen::kClosed) {
    open_t_ = closing_ ? std::max(0.0f, open_t_ - dt / 0.14f) : std::min(1.0f, open_t_ + dt / 0.18f);
    if (closing_ && open_t_ <= 0.0f) {
      screen_ = Screen::kClosed;
      closing_ = false;
      drain_ = true;
      for (auto& closed : std::exchange(title_closed_, {})) closed();
    }
  }
  if (screen_ != Screen::kClosed) {
    window_holds_input_ = false;
    CaptureMouse();
    if (!closing_) HandleInput(in, dt);
    Draw(ImGui::GetForegroundDrawList());
  } else {
    if (drain_ && !in.pad_held && !ImGui::IsAnyMouseDown()) drain_ = false;
    // Detached menus show over the game, under the toasts.
    DrawMenuWindows(ImGui::GetForegroundDrawList(), drain_ ? NavInput{} : in, dt);
  }
  DrawServerWarning(ImGui::GetForegroundDrawList());
  DrawToasts(ImGui::GetForegroundDrawList(), dt);
  textures_.EndFrame();
}

void GuideDialog::Startup() {
  if (started_) return;
  if (time_ < 1.0f || display_.x <= 0) return;
  if (config_.ready_for_sign_in && !config_.ready_for_sign_in()) return;
  started_ = true;
  // Player 1, from any controller.
  user_ = 0;
  controller_ = -1;
  backend_ = &BackendFor(0);
  const bool ask = !config_.sign_in_at_startup || config_.sign_in_at_startup();
  if (!backend_->remembered_gamertag().empty()) {
    backend_->SignInRemembered([this, ask](const Result& r) {
      if (r.ok) SignedInToast();
      else if (ask) OpenSignIn();
      else ShowToast({.glyph = Glyph::kInfo, .line1 = "RexLiveless", .line2 = r.error});
    });
  } else if (ask) {
    OpenSignIn();
  }
}

Backend& GuideDialog::BackendFor(int user) {
  if (!backends_[user]) {
    const std::filesystem::path dir =
        user == 0 ? config_.data_dir : config_.data_dir / ("player" + std::to_string(user + 1));
    backends_[user] = CreateServerBackend(dir, config_.on_disk_thread);
    backends_[user]->on_notification = [this](const Notification& n) { OnNotification(n); };
    live::Attach(user, backends_[user].get());
  }
  return *backends_[user];
}

int GuideDialog::PlayerFor(int controller) const {
  const int player = config_.player_for_controller ? config_.player_for_controller(controller) : controller;
  return player >= 0 && player < live::kMaxUsers ? player : -1;
}

void GuideDialog::OpenFor(int user, int controller) {
  user_ = user;
  controller_ = controller;
  backend_ = &BackendFor(user);
  message_.reset();
  // Player 1's has the game's achievements to show without an account too.
  if (user == 0 || backend_->signed_in()) {
    OpenGuide();
  } else {
    OpenSignIn();
  }
}

std::string GuideDialog::PlayerLabel() const {
  return user_ == 0 ? std::string() : "Player " + std::to_string(user_ + 1);
}

void GuideDialog::OpenGuide() {
  screen_ = Screen::kGuide;
  closing_ = false;
  open_t_ = 0.0f;
  if (draft_) {
    // Closed mid-design: back where they were.
    blade_ = BladeOf(kSettingsBlade);
  } else {
    LayoutBlades();  // with any menus added since
    ResetStacks();
    blade_ = BladeOf(kHomeBlade);
  }
  slide_ = 0.0f;
  audio::Play(Sound::kOpen);
}

void GuideDialog::OpenSignIn() {
  screen_ = Screen::kSignIn;
  closing_ = false;
  open_t_ = 0.0f;
  signin_stack_ = {Page{PageKind::kSignInHome, user_ == 0 ? "Sign In" : "Sign In - " + PlayerLabel()}};
  audio::Play(Sound::kOpen);
}

void GuideDialog::Close() {
  if (screen_ == Screen::kClosed) return;
  closing_ = true;
  audio::Play(Sound::kClose);
}

void GuideDialog::LayoutBlades() {
  std::vector<BladeSlot> left, right;
  for (const auto& menu : AppMenus()) {
    if (menu->place == MenuPlace::kLeftBlade) left.insert(left.begin(), {.menu = menu->id});
    if (menu->place == MenuPlace::kRightBlade) right.push_back({.menu = menu->id});
  }
  blades_ = std::move(left);
  for (int b = 0; b < kBladeCount; ++b) blades_.push_back({.builtin = b});
  blades_.insert(blades_.end(), right.begin(), right.end());
  stacks_.resize(blades_.size());
  for (size_t b = 0; b < stacks_.size(); ++b) {
    if (stacks_[b].empty()) stacks_[b] = {RootPage(int(b))};
  }
  blade_ = std::clamp(blade_, 0, int(blades_.size()) - 1);
}

int GuideDialog::BladeOf(int builtin) const {
  for (size_t b = 0; b < blades_.size(); ++b) {
    if (blades_[b].builtin == builtin) return int(b);
  }
  return 0;
}

Page GuideDialog::RootPage(int blade) const {
  const BladeSlot& slot = blades_[size_t(blade)];
  if (!slot.menu.empty()) {
    const auto menu = FindAppMenu(slot.menu);
    return {PageKind::kMenu, menu ? menu->title : "", slot.menu};
  }
  switch (slot.builtin) {
    case kSocialBlade: return {PageKind::kSocial, "Social"};
    case kGamesBlade: return {PageKind::kGames, "Games & Apps"};
    case kSettingsBlade: return {PageKind::kSettings, "Settings"};
    default: return {PageKind::kHome, ""};
  }
}

void GuideDialog::ResetStacks() {
  for (size_t b = 0; b < stacks_.size(); ++b) stacks_[b] = {RootPage(int(b))};
}

void GuideDialog::Push(Page page) {
  Stack().push_back(std::move(page));
  slide_ = 1.0f;
}

void GuideDialog::Pop() {
  if (Current().kind == PageKind::kThemeDesigner && !LeaveDesigner([this] { Pop(); })) return;
  if (Stack().size() > 1) {
    Stack().pop_back();
    slide_ = -1.0f;
    audio::Play(Sound::kBack);
    // Backed out of choosing a gamerpic for a profile already made.
    if (Stack().size() == 1) FinishSignUp();
  } else {
    Close();  // leaving the sign-in screen plays offline
  }
}

void GuideDialog::SwitchBlade(int delta) {
  const int next = std::clamp(blade_ + delta, 0, int(blades_.size()) - 1);
  if (next == blade_) return;
  blade_ = next;
  // The settings blade keeps a theme being designed.
  if (!(draft_ && blade_ == BladeOf(kSettingsBlade))) stacks_[size_t(blade_)] = {RootPage(blade_)};
  slide_ = float(delta);
  audio::Play(delta < 0 ? Sound::kPageLeft : Sound::kPageRight);
}

void ConfigureFonts(ImFontAtlas* atlas) {
  ui::ConfigureFonts(atlas);
}

void AddCredit(std::string who, std::string what) {
  std::lock_guard lock(g_credits_mutex);
  AppCredits().push_back({std::move(who), std::move(what)});
}

void Install(Config config) {
  if (!g_dialog) g_dialog = new GuideDialog(std::move(config));
}

void Draw() {
  GuideDialog* dialog = g_dialog;
  if (!dialog) return;
  dialog->OnDraw(ImGui::GetIO());
  dialog->TellHost();
}

void Shutdown() {
  delete g_dialog.exchange(nullptr);
}

void Toggle() {
  if (GuideDialog* dialog = g_dialog) dialog->RequestToggle();
}

void ShowAchievements(std::function<void()> closed) {
  Ask({.kind = Request::Kind::kAchievements, .closed = std::move(closed)});
}

void ShowSignIn(std::function<void()> closed) {
  Ask({.kind = Request::Kind::kSignIn, .closed = std::move(closed)});
}

void ShowGamercard(uint64_t xuid, std::function<void()> closed) {
  Ask({.kind = Request::Kind::kGamercard, .xuid = xuid, .closed = std::move(closed)});
}

void AchievementUnlocked(uint32_t id) {
  if (GuideDialog* dialog = g_dialog) dialog->AchievementUnlocked(id);
}

void SetToastPosition(uint32_t position) {
  if (GuideDialog* dialog = g_dialog) dialog->SetToastPosition(position);
}

bool ShowTitleKeyboard(KeyboardRequest request) {
  if (!g_dialog) return false;
  std::lock_guard lock(g_title_keyboard_mutex);
  g_title_keyboards.push_back(std::move(request));
  return true;
}

bool IsOpen() {
  const GuideDialog* dialog = g_dialog;
  return dialog && dialog->input_held();
}

bool SignedIn(int user) {
  return live::Snapshot(user).signed_in;
}

}  // namespace rexglue_guide
